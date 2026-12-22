Attribute VB_Name = "SupMailCapture"
' =============================================================================
' SupMailCapture - capture des e-mails recus pour SupMail (phase 1, F1)
'
' Outlook classique ne sait pas enregistrer un e-mail au format .eml : cette
' macro le reconstruit. Elle lit les en-tetes Internet d'origine du message,
' puis ecrit le corps texte, le corps HTML et les pieces jointes en MIME
' (base64), dans le dossier de depot de SupMail :
'     %LOCALAPPDATA%\SupMail\depot\AAAAMMJJ-HHMMSS-xxxxxxxx.eml
' Un element Outlook joint ("Transferer comme piece jointe") est rouvert et
' reecrit de la meme facon, en partie message/rfc822 (un seul niveau).
'
' Points d'entree : SupMail_Capturer (appele par Application_NewMailEx), SupMail_Rattraper
' (Application_Startup, puis fin du premier envoi/reception : e-mails arrives Outlook ferme ;
' aussi par Alt+F8) et SupMail_ExporterSelection (Alt+F8).
'
' Regles :
'   - la macro ne fait que LIRE Outlook : jamais d'enregistrement de l'element, de deplacement,
'     de suppression ni de changement d'etat lu / non lu ; un element joint rouvert depuis sa
'     copie .msg (OpenSharedItem) est ferme sans enregistrement ;
'   - aucune boite de dialogue : les erreurs vont dans journal\capture.log,
'     sans objet ni expediteur (donnees personnelles) ;
'   - le fichier est ecrit en .tmp puis renomme en .eml une fois complet.
'
' Ce fichier est en ASCII pur : l'editeur VBA importe les .bas dans la page
' de code Windows, les accents seraient abimes.
' =============================================================================
Option Explicit

' "" = %LOCALAPPDATA%\SupMail (doit correspondre au dossier de donnees de supmail.exe)
Private Const DOSSIER_DONNEES As String = ""
' Pieces jointes plus grosses : non exportees (encoder 25 Mo en VBA bloquerait Outlook)
Private Const TAILLE_MAX_PJ As Long = 26214400
' Taille visee pour le .eml complet. supmail.exe refuse plus de 25 Mo, et le base64 grossit
' les pieces jointes d'environ 37 % : une piece qui ferait depasser ce budget n'est pas exportee.
Private Const TAILLE_MAX_EML As Double = 25165824
' Le rattrapage reprend un peu avant son point de depart (minutes) : un e-mail synchronise en
' retard n'est pas perdu, et supmail.exe retire les doublons.
Private Const MARGE_RATTRAPAGE As Long = 10
Private Const DOSSIER_RECEPTION As Long = 6     ' olFolderInbox
Private Const DOSSIER_INDESIRABLES As Long = 23 ' olFolderJunk
' Annees plausibles pour une date lue dans Outlook : il met l'an 4501 pour "aucune date"
' (brouillon, element jamais remis).
Private Const ANNEE_MIN As Long = 1980
Private Const ANNEE_MAX As Long = 4000

Private Const PR_TRANSPORT_MESSAGE_HEADERS As String = "http://schemas.microsoft.com/mapi/proptag/0x007D001F"
Private Const PR_INTERNET_MESSAGE_ID As String = "http://schemas.microsoft.com/mapi/proptag/0x1035001F"
Private Const PR_ATTACH_MIME_TAG As String = "http://schemas.microsoft.com/mapi/proptag/0x370E001F"
Private Const PR_ATTACH_CONTENT_ID As String = "http://schemas.microsoft.com/mapi/proptag/0x3712001F"
Private Const PR_ATTACHMENT_HIDDEN As String = "http://schemas.microsoft.com/mapi/proptag/0x7FFE000B"
Private Const PR_SENDER_SMTP_ADDRESS As String = "http://schemas.microsoft.com/mapi/proptag/0x5D01001F"
Private Const PR_SMTP_ADDRESS As String = "http://schemas.microsoft.com/mapi/proptag/0x39FE001F"
' Dates (PT_SYSTIME) : PropertyAccessor.GetProperty les rend deja en UTC, a la seconde.
Private Const PR_MESSAGE_DELIVERY_TIME As String = "http://schemas.microsoft.com/mapi/proptag/0x0E060040"
Private Const PR_CLIENT_SUBMIT_TIME As String = "http://schemas.microsoft.com/mapi/proptag/0x00390040"

Private Const PJ_PAR_VALEUR As Long = 1        ' olByValue
Private Const PJ_ELEMENT_INCLUS As Long = 5    ' olEmbeddeditem
Private Const DESTINATAIRE_A As Long = 1       ' olTo (olRequired pour une reunion)
Private Const DESTINATAIRE_CC As Long = 2      ' olCC (olOptional pour une reunion)
' Plafond de chaque liste To ou Cc reconstruite (adresses, octets UTF-8 comptes large) : bien sous
' la ligne d'en-tete de 64 Ko que supmail accepte, et autant de recherches dans l'annuaire au plus.
Private Const DESTINATAIRES_MAX As Long = 200
Private Const DESTINATAIRES_OCTETS_MAX As Double = 16384
Private Const FORMAT_TEXTE_BRUT As Long = 1    ' olFormatPlain
Private Const ENREGISTRER_ICAL As Long = 8      ' olICal
Private Const FERMER_SANS_ENREGISTRER As Long = 1 ' olDiscard
' Type annonce d'un element Outlook joint garde tel quel (fichier .msg).
Private Const TYPE_MSG_OUTLOOK As String = "application/vnd.ms-outlook"
' Type d'un element Outlook joint reecrit en RFC 822.
Private Const TYPE_MESSAGE_INCLUS As String = "message/rfc822"
' Longueur maximale (caracteres) du titre qui sert de nom a un element joint.
Private Const NOM_INCLUS_MAX As Long = 120
' Niveaux : l'e-mail capture, puis un element Outlook joint (rouvert une seule fois, sans recursion).
Private Const NIVEAU_CAPTURE As Long = 0
Private Const NIVEAU_INCLUS As Long = 1

Private Const FLUX_BINAIRE As Long = 1         ' adTypeBinary
Private Const FLUX_TEXTE As Long = 2           ' adTypeText
Private Const ECRASER As Long = 2              ' adSaveCreateOverWrite

' Resultats de SupMail_Capturer.
Private Const CAPTURE_OK As Long = 0
Private Const CAPTURE_IGNOREE As Long = 1
Private Const CAPTURE_ECHEC As Long = 2

' Une piece jointe a exporter, copiee dans le dossier des copies de travail (DossierTemp).
Private Type PartieAExporter
    Nom As String
    TypeMime As String
    ContentId As String
    EnLigne As Boolean
    CheminTemp As String
    Inclus As Boolean           ' message RFC 822 reecrit par la macro : copie telle quelle (8bit)
End Type

' Un message a ecrire (l'e-mail capture ou un element joint rouvert) : corps, pieces preparees,
' lignes X-SupMail-PJ-Ignoree.
Private Type ContenuMessage
    Corps As String
    Html As String
    CorpsDisponible As Boolean
    Prefixe As String           ' "" ou "<nom du message joint>/" devant les noms des pieces ignorees
    Ignorees As String
    Parties() As PartieAExporter
    NbParties As Long
End Type

Private hasardInitialise As Boolean
' Objets et chemins gardes entre deux captures (voir Fso et DossierBase).
Private fsoPartage As Object
Private dossierBaseCalcule As String
' Vrai pendant SupMail_Rattraper. Un rattrapage demande entre-temps (fin de synchronisation pendant
' celui du demarrage) n'est pas lance en parallele : il est refait juste apres.
Private rattrapageEnCours As Boolean
Private rattrapageRedemande As Boolean

' -----------------------------------------------------------------------------
' Points d'entree
' -----------------------------------------------------------------------------

' Capture un element Outlook (MailItem ou MeetingItem) ; les autres types sont ignores.
' Renvoie CAPTURE_OK, CAPTURE_IGNOREE ou CAPTURE_ECHEC. Ne laisse jamais remonter d'erreur
' vers Outlook : une erreur est journalisee, puis Resume Nettoyage quitte le gestionnaire
' avant de retirer le .tmp et les copies de travail (tmp\ du dossier de donnees).
Public Function SupMail_Capturer(ByVal item As Object) As Long
    Dim typeItem As String, etape As String, reussi As Boolean
    Dim depot As String, nom As String, chemin As String, cheminTemp As String
    Dim flux As Object, contenu As ContenuMessage, supplement As String, recu As Date

    SupMail_Capturer = CAPTURE_ECHEC
    On Error GoTo Echec
    etape = "type"
    typeItem = TypeName(item)
    If typeItem <> "MailItem" And typeItem <> "MeetingItem" Then
        Journaliser "element ignore (type " & typeItem & ")"
        SupMail_Capturer = CAPTURE_IGNOREE
        Exit Function
    End If

    etape = "dossiers"
    depot = PreparerDossiers()
    nom = NomFichier(item.PropertyAccessor)
    chemin = depot & "\" & nom
    cheminTemp = chemin & ".tmp"

    ' 1. En-tetes X-SupMail-* du premier niveau. Sans heure de remise plausible (brouillon...),
    '    X-SupMail-Recu n'est pas ecrit : supmail.exe prend alors Received:, puis Date, puis l'heure
    '    de traitement.
    etape = "heure de reception"
    supplement = "X-SupMail-Capture: 1" & vbCrLf
    If typeItem = "MeetingItem" Then
        supplement = supplement & "X-SupMail-Type: reunion" & vbCrLf
    Else
        supplement = supplement & "X-SupMail-Type: mail" & vbCrLf
    End If
    If HeureReception(item, recu) Then supplement = supplement & "X-SupMail-Recu: " & DateRfc5322(recu) & vbCrLf

    ' 2. Corps et pieces jointes (elements joints reecrits, invitation) : ce qui sera exporte est
    '    decide avant d'ecrire les en-tetes, dans la limite de TAILLE_MAX_EML.
    PreparerMessage item, NIVEAU_CAPTURE, "", TAILLE_MAX_EML, contenu, etape

    ' 3. En-tetes, corps et pieces.
    Set flux = NouveauFluxTexte()
    EcrireMessage flux, item, contenu, supplement, etape

    ' 4. Enregistrement sans BOM, puis renommage .tmp -> .eml.
    etape = "enregistrement"
    SauverSansBom flux, cheminTemp
    Set flux = Nothing
    RenommerFichier cheminTemp, nom
    reussi = True
    SupMail_Capturer = CAPTURE_OK
    ' Le point de depart du rattrapage ne bouge pas ici : seul SupMail_Rattraper le fait avancer,
    ' apres un parcours complet. Sinon un e-mail capture par NewMailEx ferait sauter ceux, plus
    ' anciens, qu'aucun parcours n'a encore vus (synchronisation apres un demarrage, une veille).

Nettoyage:
    On Error Resume Next
    If Not flux Is Nothing Then flux.Close
    If Not reussi Then SupprimerFichier cheminTemp
    NettoyerTemporaires contenu
    Exit Function

Echec:
    ' Numero et etape seulement : la description d'une erreur peut citer un nom de fichier.
    Journaliser "erreur " & Err.Number & " (etape " & etape & ", type " & typeItem & ")"
    Resume Nettoyage
End Function

' Exporte les elements selectionnes dans Outlook (historique, autres dossiers, essais).
Public Sub SupMail_ExporterSelection()
    Dim selection As Object, el As Object, i As Long, n As Long
    Dim nbCaptures As Long, nbIgnores As Long, nbEchecs As Long
    On Error Resume Next
    Set selection = Application.ActiveExplorer.Selection
    If selection Is Nothing Then Exit Sub
    n = selection.Count
    For i = 1 To n
        Set el = Nothing
        Set el = selection.item(i)
        If el Is Nothing Then
            nbEchecs = nbEchecs + 1
        Else
            Compter SupMail_Capturer(el), nbCaptures, nbIgnores, nbEchecs
        End If
    Next i
    Set el = Nothing
    Journaliser "exporter la selection : " & Bilan(nbCaptures, nbIgnores, nbEchecs)
End Sub

' Rattrapage : au demarrage d'Outlook (Application_Startup), a la fin du premier envoi/reception
' (ThisOutlookSession), ou par Alt+F8. Exporte les elements de la boite de reception et du courrier
' indesirable remis depuis le point de depart (journal\derniere-capture.txt), moins
' MARGE_RATTRAPAGE minutes. supmail.exe retire ceux qui etaient deja captures (doublons).
' Le point de depart n'avance qu'ici, une fois le parcours termine, jusqu'a l'heure de remise la
' plus recente qu'il a vue : un element qu'aucun parcours n'a vu reste dans la fenetre du suivant.
' Sans point de depart valide (premiere execution, fichier illisible ou portant une date
' impossible), l'heure actuelle est notee et rien n'est exporte. Ne laisse jamais remonter d'erreur.
Public Sub SupMail_Rattraper()
    Dim ids As Collection, el As Object, i As Long, etape As String
    Dim depart As Date, depuis As Date, limite As Date, plusRecent As Date
    Dim nbCaptures As Long, nbIgnores As Long, nbEchecs As Long, erreurIndesirables As Long

    If rattrapageEnCours Then
        rattrapageRedemande = True
        Exit Sub
    End If
    rattrapageEnCours = True
    rattrapageRedemande = False
    On Error GoTo Echec
    etape = "point de depart"
    If Not LireDerniereCapture(depart) Then
        If Fso().FileExists(FichierEtat()) Then
            etape = "point de depart invalide"
        Else
            etape = "premiere execution"
        End If
        ' Journalise seulement ce qui a vraiment ete ecrit.
        If NoterCapture(MaintenantUtc()) Then
            Journaliser "rattrapage : " & etape & ", point de depart note"
        Else
            Journaliser "rattrapage : " & etape & ", point de depart non enregistre"
        End If
        GoTo Fin
    End If
    NettoyerDossierTemp
    depuis = DateAdd("n", -MARGE_RATTRAPAGE, depart)
    limite = DateAdd("d", 1, MaintenantUtc())
    plusRecent = depart

    ' Du plus recent au plus ancien, jusqu'au premier element remis avant le point de depart.
    ' Seuls les EntryID sont gardes (Outlook limite le nombre d'elements ouverts a la fois).
    Set ids = New Collection
    etape = "boite de reception"
    ListerDepuis DOSSIER_RECEPTION, depuis, limite, ids, plusRecent
    ' Un compte sans courrier indesirable (ou un dossier illisible) n'empeche pas le rattrapage de
    ' la boite de reception.
    etape = "courrier indesirable"
    On Error Resume Next
    ListerDepuis DOSSIER_INDESIRABLES, depuis, limite, ids, plusRecent
    erreurIndesirables = Err.Number
    On Error GoTo Echec
    If erreurIndesirables <> 0 Then
        Journaliser "rattrapage : courrier indesirable illisible (erreur " & erreurIndesirables & ")"
    End If

    ' Du plus ancien au plus recent, dossier par dossier.
    etape = "capture"
    For i = ids.Count To 1 Step -1
        Set el = ElementParId(ids(i))
        If el Is Nothing Then
            nbEchecs = nbEchecs + 1
        Else
            Compter SupMail_Capturer(el), nbCaptures, nbIgnores, nbEchecs
        End If
        Set el = Nothing
    Next i
    Journaliser "rattrapage depuis " & DateIso(depuis) & " : " & Bilan(nbCaptures, nbIgnores, nbEchecs)

    ' Parcours termine. Si toutes les captures ont echoue (depot inaccessible, disque plein...), le
    ' point de depart ne bouge pas et le prochain rattrapage les retente. Un echec isole est dans
    ' capture.log : l'element se reexporte avec SupMail_ExporterSelection.
    etape = "point de depart"
    If plusRecent > depart And (nbEchecs = 0 Or nbCaptures + nbIgnores > 0) Then
        If Not NoterCapture(plusRecent) Then Journaliser "rattrapage : point de depart non enregistre"
    End If

Fin:
    rattrapageEnCours = False
    If rattrapageRedemande Then SupMail_Rattraper    ' un seul niveau : la demande est effacee au debut
    Exit Sub

Echec:
    Journaliser "rattrapage : erreur " & Err.Number & " (etape " & etape & ")"
    Resume Fin
End Sub

' Ajoute a ids les EntryID des elements du dossier par defaut numero (DOSSIER_RECEPTION,
' DOSSIER_INDESIRABLES) remis depuis depuis, du plus recent au plus ancien. plusRecent recoit la
' plus recente de leurs heures de remise qui ne depasse pas limite (une heure dans le futur ne doit
' pas devenir le point de depart). Les erreurs remontent a l'appelant.
Private Sub ListerDepuis(ByVal numero As Long, ByVal depuis As Date, ByVal limite As Date, _
                         ByVal ids As Collection, ByRef plusRecent As Date)
    Dim elements As Object, el As Object, u As Date
    Set elements = Application.Session.GetDefaultFolder(numero).Items
    elements.Sort "[ReceivedTime]", True
    Set el = elements.GetFirst
    Do While Not el Is Nothing
        ' Sans heure de remise plausible (brouillon, an 4501 pour Outlook) : ni exporte, ni compte.
        If HeureRemise(el, u) Then
            If u < depuis Then Exit Do
            ids.Add el.EntryID
            If u <= limite And u > plusRecent Then plusRecent = u
        End If
        Set el = elements.GetNext
    Loop
End Sub

' Element Outlook d'apres son EntryID ; Nothing s'il a disparu entre-temps.
Private Function ElementParId(ByVal id As String) As Object
    On Error Resume Next
    Set ElementParId = Application.Session.GetItemFromID(id)
End Function

' Ajoute le resultat d'une capture au bon compteur.
Private Sub Compter(ByVal resultat As Long, ByRef nbCaptures As Long, ByRef nbIgnores As Long, _
                    ByRef nbEchecs As Long)
    Select Case resultat
    Case CAPTURE_OK
        nbCaptures = nbCaptures + 1
    Case CAPTURE_IGNOREE
        nbIgnores = nbIgnores + 1
    Case Else
        nbEchecs = nbEchecs + 1
    End Select
End Sub

Private Function Bilan(ByVal nbCaptures As Long, ByVal nbIgnores As Long, ByVal nbEchecs As Long) As String
    Bilan = nbCaptures & " capture(s), " & nbIgnores & " ignore(s), " & nbEchecs & " echec(s)"
End Function

' -----------------------------------------------------------------------------
' Point de depart du rattrapage (journal\derniere-capture.txt)
' -----------------------------------------------------------------------------

' Une ligne "AAAA-MM-JJTHH:MM:SSZ" en UTF-8 : heure de remise UTC la plus recente vue par un
' rattrapage complet (ou heure de la premiere execution). Seul SupMail_Rattraper l'ecrit.
Private Function FichierEtat() As String
    FichierEtat = DossierBase() & "\journal\derniere-capture.txt"
End Function

' False si le fichier manque, n'a pas le format attendu ou porte une date impossible : annee hors
' de ANNEE_MIN..ANNEE_MAX, ou plus d'un jour d'avance sur l'horloge. Une ancienne version de la
' macro a pu y ecrire l'an 4500 ("aucune date" pour Outlook), ce qui bloquait le rattrapage.
Private Function LireDerniereCapture(ByRef u As Date) As Boolean
    Dim t As String, d As Date
    LireDerniereCapture = False
    On Error GoTo Illisible
    If Not Fso().FileExists(FichierEtat()) Then Exit Function
    t = Replace(LireFichierUtf8(FichierEtat()), ChrW(65279), "")      ' BOM eventuel
    t = Trim$(Replace(Replace(t, vbCr, ""), vbLf, ""))
    If Len(t) <> 20 Or Mid$(t, 5, 1) <> "-" Or Mid$(t, 11, 1) <> "T" Or Right$(t, 1) <> "Z" Then Exit Function
    d = DateSerial(CInt(Left$(t, 4)), CInt(Mid$(t, 6, 2)), CInt(Mid$(t, 9, 2))) _
        + TimeSerial(CInt(Mid$(t, 12, 2)), CInt(Mid$(t, 15, 2)), CInt(Mid$(t, 18, 2)))
    If DateIso(d) <> t Then Exit Function                ' mois 13, 25 h... : refuse
    If Not DatePlausible(d) Then Exit Function
    If d > DateAdd("d", 1, MaintenantUtc()) Then Exit Function
    u = d
    LireDerniereCapture = True
    Exit Function
Illisible:
    LireDerniereCapture = False
End Function

' Note u (heure de remise UTC) comme point de depart du prochain rattrapage, s'il est plus recent
' que celui deja note et plausible : annee de ANNEE_MIN a ANNEE_MAX, au plus un jour d'avance sur
' l'horloge. Cree journal\ si besoin. True si le fichier, relu, contient bien u. Ne leve jamais
' d'erreur.
Private Function NoterCapture(ByVal u As Date) As Boolean
    Dim avant As Date, relu As Date
    NoterCapture = False
    On Error GoTo Fin
    If Not DatePlausible(u) Then Exit Function
    If u > DateAdd("d", 1, MaintenantUtc()) Then Exit Function
    If LireDerniereCapture(avant) Then
        If u <= avant Then Exit Function
    End If
    CreerDossier DossierBase()
    CreerDossier DossierBase() & "\journal"
    EcrireFichierUtf8 FichierEtat(), DateIso(u) & vbCrLf
    If LireDerniereCapture(relu) Then NoterCapture = (DateIso(relu) = DateIso(u))
Fin:
End Function

' Heure UTC actuelle, a la seconde.
Private Function MaintenantUtc() As Date
    MaintenantUtc = LocalVersUtc(Application.Session.GetDefaultFolder(DOSSIER_RECEPTION).PropertyAccessor, Now)
End Function

' AAAA-MM-JJTHH:MM:SSZ d'une heure UTC.
Private Function DateIso(ByVal u As Date) As String
    DateIso = Year(u) & "-" & Deux(Month(u)) & "-" & Deux(Day(u)) & "T" & Deux(Hour(u)) & ":" _
              & Deux(Minute(u)) & ":" & Deux(Second(u)) & "Z"
End Function

' -----------------------------------------------------------------------------
' En-tetes
' -----------------------------------------------------------------------------

' En-tetes Internet d'origine, "" s'ils sont absents (messages internes Exchange).
Private Function EntetesTransport(ByVal item As Object) As String
    Dim v As Variant
    On Error Resume Next
    v = item.PropertyAccessor.GetProperty(PR_TRANSPORT_MESSAGE_HEADERS)
    If Err.Number <> 0 Or IsEmpty(v) Or IsNull(v) Then
        EntetesTransport = ""
    Else
        EntetesTransport = CStr(v)
    End If
End Function

' Retire MIME-Version, Content-Type et Content-Transfer-Encoding (la macro reencode le corps)
' avec leurs lignes de continuation, ainsi que tout en-tete X-SupMail-* venu de l'exterieur
' (un expediteur ne doit pas pouvoir les falsifier). typeOrigine recoit l'ancien Content-Type.
' Les lignes qui ne sont pas des champs "Nom: valeur" (une banniere comme "Microsoft Mail
' Internet Headers Version 2.0") sont retirees avec leurs continuations ; les lignes vides du
' debut sont sautees, et les lignes de continuation d'avant le premier champ retirees : le fichier
' commence par un champ. aFrom dit si un champ From a ete garde ; s'il n'y en a pas, l'appelant
' reconstruit les en-tetes.
Private Function NettoyerEntetes(ByVal brut As String, ByRef typeOrigine As String, _
                                 ByRef aFrom As Boolean) As String
    Dim lignes() As String, i As Long, ligne As String, nomChamp As String, nomBrut As String
    Dim ignorer As Boolean, dansType As Boolean, debut As Boolean, resultat As String, p As Long

    typeOrigine = ""
    aFrom = False
    debut = True
    ignorer = True                                      ' rien a garder avant le premier champ
    brut = Replace(brut, vbCrLf, vbLf)
    lignes = Split(brut, vbLf)
    For i = LBound(lignes) To UBound(lignes)
        ligne = lignes(i)
        If Len(ligne) = 0 Then
            If Not debut Then Exit For                  ' fin des en-tetes
        ElseIf Left$(ligne, 1) = " " Or Left$(ligne, 1) = vbTab Then
            If dansType Then typeOrigine = typeOrigine & " " & Trim$(Replace(ligne, vbTab, " "))
            If Not ignorer Then resultat = resultat & ligne & vbCrLf
        Else
            debut = False
            p = InStr(ligne, ":")
            nomBrut = ""
            If p > 1 Then nomBrut = RTrim$(Left$(ligne, p - 1))
            If Not NomChampValide(nomBrut) Then
                ignorer = True                          ' pas un champ : retire avec ses continuations
                dansType = False
            Else
                ligne = nomBrut & Mid$(ligne, p)        ' "Nom : v" (forme ancienne) devient "Nom: v"
                nomChamp = LCase$(nomBrut)
                dansType = (nomChamp = "content-type")
                ignorer = dansType Or nomChamp = "mime-version" Or nomChamp = "content-transfer-encoding" _
                          Or Left$(nomChamp, 10) = "x-supmail-"
                If dansType Then typeOrigine = Trim$(Mid$(ligne, Len(nomBrut) + 2))
                If nomChamp = "from" Then aFrom = True
                If Not ignorer Then resultat = resultat & ligne & vbCrLf
            End If
        End If
    Next i
    NettoyerEntetes = resultat
End Function

' Nom de champ d'en-tete valide : caracteres ASCII visibles, sans ':' (RFC 5322).
Private Function NomChampValide(ByVal nom As String) As Boolean
    Dim i As Long, c As Long
    NomChampValide = False
    If Len(nom) = 0 Then Exit Function
    For i = 1 To Len(nom)
        c = AscW(Mid$(nom, i, 1))
        If c < 33 Or c > 126 Or c = 58 Then Exit Function
    Next i
    NomChampValide = True
End Function

' En-tetes reconstruits depuis les proprietes de l'element (quand les en-tetes d'origine manquent).
' To et Cc viennent des destinataires (adresses SMTP), pas de item.To qui ne donne que des noms.
' Sans adresse SMTP pour l'expediteur, From reste sans adresse et X-SupMail-Expediteur le signale.
' Sans heure d'envoi plausible (brouillon), il n'y a pas de Date. Une liste To ou Cc arretee au
' plafond (DESTINATAIRES_MAX, DESTINATAIRES_OCTETS_MAX) est signalee par
' X-SupMail-Destinataires: tronques.
Private Function EntetesSynthetiques(ByVal item As Object) As String
    Dim s As String, adresse As String, nom As String, idMessage As String, liste As String
    Dim envoi As Date, tronque As Boolean
    On Error Resume Next
    adresse = AdresseSmtpExpediteur(item)
    nom = item.SenderName
    s = "From: " & BoiteAuxLettres(nom, adresse) & vbCrLf
    tronque = False
    liste = ""
    liste = ListeDestinataires(item, DESTINATAIRE_A, tronque)
    If Len(liste) > 0 Then s = s & "To: " & liste & vbCrLf
    liste = ""
    liste = ListeDestinataires(item, DESTINATAIRE_CC, tronque)
    If Len(liste) > 0 Then s = s & "Cc: " & liste & vbCrLf
    s = s & "Subject: " & MotEncodeEntete(item.Subject) & vbCrLf
    If HeureEnvoi(item, envoi) Then s = s & "Date: " & DateRfc5322(envoi) & vbCrLf
    idMessage = UneLigne(ProprieteTexte(item.PropertyAccessor, PR_INTERNET_MESSAGE_ID))
    If Len(idMessage) > 0 Then s = s & "Message-ID: " & idMessage & vbCrLf
    s = s & "X-SupMail-Entetes: synthetiques" & vbCrLf
    If tronque Then s = s & "X-SupMail-Destinataires: tronques" & vbCrLf
    If Len(adresse) = 0 Then
        s = s & "X-SupMail-Expediteur: sans-adresse-smtp" & vbCrLf
        Journaliser "adresse SMTP de l'expediteur introuvable (en-tetes reconstruits)"
    End If
    EntetesSynthetiques = s
End Function

' "Nom" <adresse> (mot encode si le nom n'est pas en ASCII), ou <adresse> seule si le nom
' manque ou repete l'adresse.
Private Function BoiteAuxLettres(ByVal nom As String, ByVal adresse As String) As String
    If Len(nom) = 0 Or StrComp(nom, adresse, vbTextCompare) = 0 Then
        BoiteAuxLettres = "<" & adresse & ">"
    Else
        BoiteAuxLettres = PhraseEntete(nom) & " <" & adresse & ">"
    End If
End Function

' Adresse SMTP de l'expediteur. Un expediteur Exchange a une adresse X500 ("/O=..."), sans "@" :
' on essaie l'annuaire (GetExchangeUser), puis PR_SENDER_SMTP_ADDRESS. "" si rien ne convient.
Private Function AdresseSmtpExpediteur(ByVal item As Object) As String
    Dim adresse As String
    On Error Resume Next
    adresse = item.SenderEmailAddress
    If Not EstAdresseSmtp(adresse) Then adresse = item.Sender.GetExchangeUser().PrimarySmtpAddress
    If Not EstAdresseSmtp(adresse) Then adresse = ProprieteTexte(item.PropertyAccessor, PR_SENDER_SMTP_ADDRESS)
    If Not EstAdresseSmtp(adresse) Then adresse = ""
    AdresseSmtpExpediteur = adresse
End Function

' Destinataires d'un type (DESTINATAIRE_A ou DESTINATAIRE_CC) en liste RFC 5322, une adresse par
' ligne : la valeur est pliee (CRLF et espace) apres chaque virgule. Les destinataires sans adresse
' SMTP sont omis. La liste s'arrete avant le destinataire qui lui ferait passer DESTINATAIRES_MAX
' adresses ou DESTINATAIRES_OCTETS_MAX octets, et tronque passe alors a True : sans ce plafond, un
' envoi interne a plus de 1 000 etudiants donnerait une ligne que supmail refuse (quarantaine), et
' autant de recherches dans l'annuaire Exchange.
Private Function ListeDestinataires(ByVal item As Object, ByVal typeDestinataire As Long, _
                                    ByRef tronque As Boolean) As String
    Dim destinataires As Object, r As Object, nom As String, adresse As String, liste As String
    Dim entree As String, i As Long, n As Long, t As Long, nb As Long, octets As Double
    On Error Resume Next
    Set destinataires = item.Recipients
    n = 0
    n = destinataires.Count
    For i = 1 To n
        Set r = Nothing
        t = -1
        Set r = destinataires.item(i)
        t = r.Type
        If t = typeDestinataire Then
            If nb >= DESTINATAIRES_MAX Then
                tronque = True
                Exit For
            End If
            nom = ""
            adresse = ""
            entree = ""
            nom = r.Name
            adresse = AdresseSmtpDestinataire(r)
            If Len(adresse) > 0 Then
                entree = BoiteAuxLettres(nom, adresse)
                If nb > 0 Then entree = "," & vbCrLf & " " & entree
                If octets + OctetsUtf8Max(entree) > DESTINATAIRES_OCTETS_MAX Then
                    tronque = True
                    Exit For
                End If
                liste = liste & entree
                octets = octets + OctetsUtf8Max(entree)
                nb = nb + 1
            End If
        End If
    Next i
    ListeDestinataires = liste
End Function

' Majorant de la taille UTF-8 d'un texte : 3 octets par caractere UTF-16 des qu'il y en a un hors
' ASCII (une paire de substitution, 2 caracteres, fait 4 octets).
Private Function OctetsUtf8Max(ByVal s As String) As Double
    Dim i As Long, c As Long
    For i = 1 To Len(s)
        c = AscW(Mid$(s, i, 1))
        If c < 0 Or c > 127 Then
            OctetsUtf8Max = 3# * Len(s)
            Exit Function
        End If
    Next i
    OctetsUtf8Max = Len(s)
End Function

' Adresse SMTP d'un destinataire : PR_SMTP_ADDRESS, puis Address, puis l'annuaire Exchange.
Private Function AdresseSmtpDestinataire(ByVal r As Object) As String
    Dim adresse As String
    On Error Resume Next
    adresse = ProprieteTexte(r.PropertyAccessor, PR_SMTP_ADDRESS)
    If Not EstAdresseSmtp(adresse) Then adresse = r.Address
    If Not EstAdresseSmtp(adresse) Then adresse = r.AddressEntry.GetExchangeUser().PrimarySmtpAddress
    If Not EstAdresseSmtp(adresse) Then adresse = ""
    AdresseSmtpDestinataire = adresse
End Function

' Vrai pour une adresse partie@domaine utilisable dans un en-tete : pas d'adresse X500 ("/O=..."),
' ni blanc, guillemet, virgule ou chevron.
Private Function EstAdresseSmtp(ByVal a As String) As Boolean
    Dim p As Long, i As Long, c As Long
    EstAdresseSmtp = False
    p = InStr(a, "@")
    If p < 2 Or p = Len(a) Or Left$(a, 1) = "/" Then Exit Function
    For i = 1 To Len(a)
        c = AscW(Mid$(a, i, 1))
        If (c >= 0 And c <= 32) Or c = 34 Or c = 44 Or c = 60 Or c = 62 Then Exit Function
    Next i
    EstAdresseSmtp = True
End Function

' Date RFC 5322 d'une heure deja en UTC, avec noms anglais ecrits en dur (Format() depend de la
' langue de Windows).
Private Function DateRfc5322(ByVal u As Date) As String
    Dim jours As Variant, mois As Variant
    jours = Array("Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat")
    mois = Array("Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec")
    DateRfc5322 = jours(Weekday(u, vbSunday) - 1) & ", " & Day(u) & " " & mois(Month(u) - 1) & " " _
                  & Year(u) & " " & Deux(Hour(u)) & ":" & Deux(Minute(u)) & ":" & Deux(Second(u)) & " +0000"
End Function

' Heure de remise en UTC, a la seconde : PR_MESSAGE_DELIVERY_TIME, sinon ReceivedTime. False si
' aucune n'est plausible (brouillon, element jamais remis : Outlook met l'an 4501).
Private Function HeureRemise(ByVal item As Object, ByRef u As Date) As Boolean
    Dim v As Variant
    HeureRemise = False
    On Error GoTo Absente
    If LireHeureUtc(item, PR_MESSAGE_DELIVERY_TIME, u) Then
        HeureRemise = True
    Else
        v = item.ReceivedTime
        HeureRemise = HeureLocaleUtc(item.PropertyAccessor, v, u)
    End If
    Exit Function
Absente:
    HeureRemise = False
End Function

' Heure de reception pour X-SupMail-Recu : l'heure de remise, si elle existe et n'a pas plus d'un
' jour d'avance sur l'horloge.
Private Function HeureReception(ByVal item As Object, ByRef u As Date) As Boolean
    HeureReception = False
    On Error GoTo Absente
    If Not HeureRemise(item, u) Then Exit Function
    HeureReception = (u <= DateAdd("d", 1, LocalVersUtc(item.PropertyAccessor, Now)))
    Exit Function
Absente:
    HeureReception = False
End Function

' Heure d'envoi en UTC, a la seconde (Date des en-tetes reconstruits : elle entre dans l'empreinte) :
' PR_CLIENT_SUBMIT_TIME, sinon SentOn. False si aucune n'est plausible (brouillon).
Private Function HeureEnvoi(ByVal item As Object, ByRef u As Date) As Boolean
    Dim v As Variant
    HeureEnvoi = False
    On Error GoTo Absente
    If LireHeureUtc(item, PR_CLIENT_SUBMIT_TIME, u) Then
        HeureEnvoi = True
    Else
        v = item.SentOn
        HeureEnvoi = HeureLocaleUtc(item.PropertyAccessor, v, u)
    End If
    Exit Function
Absente:
    HeureEnvoi = False
End Function

' Propriete de date MAPI lue par PropertyAccessor (deja en UTC, secondes comprises).
' False si elle manque ou n'est pas plausible.
Private Function LireHeureUtc(ByVal item As Object, ByVal propriete As String, ByRef u As Date) As Boolean
    Dim v As Variant
    LireHeureUtc = False
    On Error GoTo Absente
    v = item.PropertyAccessor.GetProperty(propriete)
    If VarType(v) <> vbDate Then Exit Function
    If Not DatePlausible(v) Then Exit Function
    u = v
    LireHeureUtc = True
    Exit Function
Absente:
    LireHeureUtc = False
End Function

' Heure locale d'Outlook (ReceivedTime, SentOn) convertie en UTC ; False si ce n'est pas une date
' plausible. Les erreurs remontent a l'appelant.
Private Function HeureLocaleUtc(ByVal pa As Object, ByVal v As Variant, ByRef u As Date) As Boolean
    HeureLocaleUtc = False
    If VarType(v) <> vbDate Then Exit Function
    If Not DatePlausible(v) Then Exit Function
    u = LocalVersUtc(pa, v)
    HeureLocaleUtc = DatePlausible(u)
End Function

' Annee comprise entre ANNEE_MIN et ANNEE_MAX.
Private Function DatePlausible(ByVal d As Date) As Boolean
    DatePlausible = (Year(d) >= ANNEE_MIN And Year(d) <= ANNEE_MAX)
End Function

' Heure locale -> UTC en gardant les secondes. LocalTimeToUTC arrondit a la minute : il ne sert
' qu'a mesurer le decalage du fuseau sur la minute pleine, arrondi au quart d'heure, et ce
' decalage est ajoute a l'heure complete.
Private Function LocalVersUtc(ByVal pa As Object, ByVal d As Date) As Date
    Dim pleine As Date, quarts As Long
    pleine = DateSerial(Year(d), Month(d), Day(d)) + TimeSerial(Hour(d), Minute(d), 0)
    quarts = CLng((pa.LocalTimeToUTC(pleine) - pleine) * 96#)
    LocalVersUtc = DateAdd("n", quarts * 15, d)
End Function

' -----------------------------------------------------------------------------
' Message : corps, pieces jointes, elements joints
' -----------------------------------------------------------------------------

' Lit le corps et prepare les pieces jointes d'un element (et, au premier niveau, l'invitation d'une
' reunion), dans la limite de budget (octets). Le corps est compte large : 2 octets par caractere,
' puis base64, plus 64 Ko d'en-tetes. prefixe precede les noms des pieces ignorees : "" pour
' l'e-mail capture, "<nom du message joint>/" pour un element joint, comme supmail nomme ses pieces.
' Les erreurs remontent a l'appelant ; les copies deja faites sont dans contenu (NettoyerTemporaires).
Private Sub PreparerMessage(ByVal item As Object, ByVal niveau As Long, ByVal prefixe As String, _
                            ByVal budget As Double, ByRef contenu As ContenuMessage, ByRef etape As String)
    Dim i As Long, n As Long
    contenu.Prefixe = prefixe
    contenu.Ignorees = ""
    contenu.NbParties = 0
    etape = "corps"                                    ' illisible pour un e-mail chiffre
    contenu.CorpsDisponible = LireCorps(item, contenu.Corps, contenu.Html)
    etape = "pieces jointes"
    budget = budget - TailleEncodee((Len(contenu.Corps) + Len(contenu.Html)) * 2#) - 65536
    n = item.Attachments.Count
    ReDim contenu.Parties(0 To n + 1)                  ' n pieces, plus l'invitation
    For i = 1 To n
        PreparerPiece item.Attachments.item(i), niveau, contenu, budget
    Next i
    If niveau = NIVEAU_CAPTURE And TypeName(item) = "MeetingItem" Then PreparerInvitation item, contenu, budget
End Sub

' Ecrit dans flux un message RFC 822 complet : en-tetes d'origine (ou reconstruits), pieces
' ignorees, X-SupMail-Corps, puis supplement (X-SupMail-Capture, -Type, -Recu au premier niveau ;
' "" pour un element joint), puis le corps texte et HTML et les pieces preparees par PreparerMessage.
' Les erreurs remontent a l'appelant.
Private Sub EcrireMessage(ByVal flux As Object, ByVal item As Object, ByRef contenu As ContenuMessage, _
                          ByVal supplement As String, ByRef etape As String)
    Dim entetes As String, entetesPropres As String, typeOrigine As String, aFrom As Boolean
    Dim frontiere As String, i As Long

    etape = "en-tetes"
    entetes = EntetesTransport(item)
    aFrom = False
    If Len(entetes) > 0 Then entetesPropres = NettoyerEntetes(entetes, typeOrigine, aFrom)
    If aFrom Then
        EcrireTexte flux, entetesPropres
        If Len(typeOrigine) > 0 Then EcrireTexte flux, "X-SupMail-Type-Origine: " & typeOrigine & vbCrLf
    Else
        ' Pas d'en-tetes d'origine, ou aucun champ From utilisable dedans : on reconstruit.
        If Len(entetes) > 0 Then Journaliser "en-tetes d'origine inutilisables, en-tetes reconstruits"
        EcrireTexte flux, EntetesSynthetiques(item)
    End If
    EcrireTexte flux, contenu.Ignorees
    If Not contenu.CorpsDisponible Then EcrireTexte flux, "X-SupMail-Corps: indisponible" & vbCrLf
    EcrireTexte flux, supplement
    frontiere = "=_SupMail_" & Hexa(16)
    EcrireTexte flux, "MIME-Version: 1.0" & vbCrLf
    EcrireTexte flux, "Content-Type: multipart/mixed; boundary=""" & frontiere & """" & vbCrLf & vbCrLf

    etape = "ecriture"
    If contenu.CorpsDisponible Then
        EcrireTexte flux, "--" & frontiere & vbCrLf
        EcrireTexte flux, "Content-Type: multipart/alternative; boundary=""" & frontiere & "_alt""" & vbCrLf & vbCrLf
        EcrireTexte flux, "--" & frontiere & "_alt" & vbCrLf
        EcrireTexte flux, "Content-Type: text/plain; charset=utf-8" & vbCrLf
        EcrireTexte flux, "Content-Transfer-Encoding: base64" & vbCrLf & vbCrLf
        EcrireTexte flux, Base64Utf8(contenu.Corps) & vbCrLf
        If Len(contenu.Html) > 0 Then
            EcrireTexte flux, "--" & frontiere & "_alt" & vbCrLf
            EcrireTexte flux, "Content-Type: text/html; charset=utf-8" & vbCrLf
            EcrireTexte flux, "Content-Transfer-Encoding: base64" & vbCrLf & vbCrLf
            EcrireTexte flux, Base64Utf8(contenu.Html) & vbCrLf
        End If
        EcrireTexte flux, "--" & frontiere & "_alt--" & vbCrLf & vbCrLf
    End If
    For i = 0 To contenu.NbParties - 1
        EcrirePiece flux, frontiere, contenu.Parties(i)
    Next i
    EcrireTexte flux, "--" & frontiere & "--" & vbCrLf
End Sub

' Lit le corps texte et HTML ; False si Outlook ne peut pas lire le corps (e-mail chiffre).
' Le HTML est facultatif : une invitation (MeetingItem) n'en a pas toujours.
Private Function LireCorps(ByVal item As Object, ByRef corps As String, ByRef html As String) As Boolean
    On Error GoTo Illisible
    corps = item.Body
    LireCorps = True
    html = ""
    On Error Resume Next
    If item.BodyFormat <> FORMAT_TEXTE_BRUT Then html = item.HTMLBody
    If Err.Number <> 0 Then html = ""
    Exit Function
Illisible:
    corps = ""
    html = ""
    LireCorps = False
End Function

' Taille approximative, en octets, de n octets une fois encodes en base64 avec des lignes CRLF.
Private Function TailleEncodee(ByVal n As Double) As Double
    TailleEncodee = Int((n + 2) / 3) * 4 * 78 / 76 + 200
End Function

' Enregistre la piece jointe dans un fichier temporaire et l'ajoute aux parties de contenu, ou
' l'ajoute aux pieces ignorees. budget : place restante (en octets encodes) pour que le .eml reste
' sous TAILLE_MAX_EML. Le corps HTML de contenu dit si la piece y est affichee.
Private Sub PreparerPiece(ByVal pj As Object, ByVal niveau As Long, ByRef contenu As ContenuMessage, _
                          ByRef budget As Double)
    Dim nom As String, p As PartieAExporter, estime As Double, typePj As Long
    On Error GoTo Echec
    nom = pj.FileName
    If Len(nom) = 0 Then nom = pj.DisplayName
    typePj = pj.Type
    If typePj <> PJ_PAR_VALEUR And typePj <> PJ_ELEMENT_INCLUS Then
        NoterIgnoree contenu, nom, "type"
        Exit Sub
    End If
    If pj.Size > TAILLE_MAX_PJ Or TailleEncodee(pj.Size) > budget Then
        NoterIgnoree contenu, nom, "taille"
        Exit Sub
    End If
    If typePj = PJ_ELEMENT_INCLUS Then
        ' Element Outlook joint ("Transferer comme piece jointe") : SaveAsFile ecrit un .msg, format
        ' Outlook et non RFC 822. Au premier niveau, PreparerElementInclus le reecrit en
        ' message/rfc822. Sinon, ou s'il echoue, le .msg est joint tel quel, et son nom et son type
        ' le disent pour que l'analyse ne prenne pas ce fichier OLE pour un ancien document Office.
        p.Nom = NomElementInclus(nom, ".msg")
        p.TypeMime = TYPE_MSG_OUTLOOK
        p.CheminTemp = DossierTemp() & "\" & Hexa(16) & ".msg"
        pj.SaveAsFile p.CheminTemp
        If niveau = NIVEAU_CAPTURE Then PreparerElementInclus p, nom, contenu, budget
    Else
        p.Nom = nom
        p.TypeMime = UneLigne(ProprieteTexte(pj.PropertyAccessor, PR_ATTACH_MIME_TAG))
        If Len(p.TypeMime) = 0 Then p.TypeMime = TypeSelonExtension(nom)
        ' En ligne seulement si le HTML affiche la piece (cid:...) ou si Outlook la cache ; une vraie
        ' piece jointe qui porte un Content-ID reste "attachment".
        p.ContentId = UneLigne(ProprieteTexte(pj.PropertyAccessor, PR_ATTACH_CONTENT_ID))
        If Left$(p.ContentId, 1) = "<" And Right$(p.ContentId, 1) = ">" Then
            p.ContentId = Mid$(p.ContentId, 2, Len(p.ContentId) - 2)
        End If
        p.EnLigne = ProprieteVraie(pj.PropertyAccessor, PR_ATTACHMENT_HIDDEN)
        If Len(p.ContentId) > 0 Then
            If InStr(1, contenu.Html, "cid:" & p.ContentId, vbTextCompare) > 0 Then p.EnLigne = True
        End If
        p.CheminTemp = DossierTemp() & "\" & Hexa(16) & ".bin"
        pj.SaveAsFile p.CheminTemp
    End If
    ' Budget compte sur le fichier ecrit (un .msg peut etre plus gros que pj.Size).
    estime = TaillePartie(p)
    If estime > budget Then
        SupprimerFichier p.CheminTemp
        NoterIgnoree contenu, nom, "taille"
        Exit Sub
    End If
    budget = budget - estime
    contenu.Parties(contenu.NbParties) = p
    contenu.NbParties = contenu.NbParties + 1
    Exit Sub
Echec:
    SupprimerFichier p.CheminTemp                     ' copie partielle eventuelle
    NoterIgnoree contenu, nom, "erreur"
End Sub

' Element Outlook joint, deja copie en .msg dans p.CheminTemp. Il est rouvert (OpenSharedItem) et
' reecrit en message RFC 822 par le meme code que l'e-mail capture (PreparerMessage, EcrireMessage),
' sans en-tetes X-SupMail-Capture, -Type ni -Recu, et sur un seul niveau : ses propres elements
' joints restent des .msg. L'element rouvert n'est jamais enregistre : il est ferme sans sauvegarde.
' Si tout va bien, p devient la partie message/rfc822 "<titre>.eml" (le .msg est supprime) et les
' pieces que le message joint n'a pas pu exporter s'ajoutent aux ignorees de contenu, ou supmail les
' voit. Sinon (erreur, element qui n'est ni un e-mail ni une reunion, trop gros), p reste le .msg.
Private Sub PreparerElementInclus(ByRef p As PartieAExporter, ByVal titre As String, _
                                  ByRef contenu As ContenuMessage, ByVal budget As Double)
    Dim inclus As Object, flux As Object, interne As ContenuMessage
    Dim nomEml As String, cheminEml As String, typeInclus As String, etape As String
    Dim reussi As Boolean

    On Error GoTo Echec
    etape = "ouverture"
    Set inclus = Application.Session.OpenSharedItem(p.CheminTemp)
    typeInclus = TypeName(inclus)
    If typeInclus <> "MailItem" And typeInclus <> "MeetingItem" Then
        Journaliser "element joint garde en .msg (type " & typeInclus & ")"
        GoTo Nettoyage
    End If
    nomEml = NomElementInclus(titre, ".eml")
    PreparerMessage inclus, NIVEAU_INCLUS, nomEml & "/", budget, interne, etape
    Set flux = NouveauFluxTexte()
    EcrireMessage flux, inclus, interne, "", etape
    etape = "enregistrement"
    cheminEml = DossierTemp() & "\" & Hexa(16) & ".eml"
    SauverSansBom flux, cheminEml
    Set flux = Nothing
    If TailleFichier(cheminEml) + 1024 > budget Then
        Journaliser "element joint garde en .msg (taille)"
    Else
        reussi = True
    End If

Nettoyage:
    On Error Resume Next
    If Not flux Is Nothing Then flux.Close
    If Not inclus Is Nothing Then inclus.Close FERMER_SANS_ENREGISTRER
    Set inclus = Nothing
    NettoyerTemporaires interne
    If reussi Then
        SupprimerFichier p.CheminTemp                  ' le .msg
        p.CheminTemp = cheminEml
        p.Nom = nomEml
        p.TypeMime = TYPE_MESSAGE_INCLUS
        p.Inclus = True
        p.EnLigne = False
        p.ContentId = ""
        contenu.Ignorees = contenu.Ignorees & interne.Ignorees
    Else
        SupprimerFichier cheminEml
    End If
    Exit Sub

Echec:
    ' Numero et etape seulement, comme pour une capture.
    Journaliser "element joint garde en .msg (erreur " & Err.Number & ", etape " & etape & ")"
    Resume Nettoyage
End Sub

' Ajoute une ligne X-SupMail-PJ-Ignoree pour la piece nom (precedee du prefixe de contenu).
Private Sub NoterIgnoree(ByRef contenu As ContenuMessage, ByVal nom As String, ByVal raison As String)
    contenu.Ignorees = contenu.Ignorees & "X-SupMail-PJ-Ignoree: " & NomAscii(contenu.Prefixe & nom) _
                       & "; raison=" & raison & vbCrLf
End Sub

' Place, en octets, que la partie prendra dans le .eml : base64, ou telle quelle (avec la marge de
' ses en-tetes) pour un message joint reecrit.
Private Function TaillePartie(ByRef p As PartieAExporter) As Double
    If p.Inclus Then
        TaillePartie = TailleFichier(p.CheminTemp) + 1024
    Else
        TaillePartie = TailleEncodee(TailleFichier(p.CheminTemp))
    End If
End Function

' Type annonce d'apres l'extension, quand Outlook n'en donne pas (PR_ATTACH_MIME_TAG vide).
' Ce n'est qu'un type declare : le vrai type est verifie plus tard sur les octets du fichier.
Private Function TypeSelonExtension(ByVal nom As String) As String
    Dim p As Long, ext As String
    p = InStrRev(nom, ".")
    If p > 0 Then ext = LCase$(Mid$(nom, p + 1))
    Select Case ext
    Case "pdf"
        TypeSelonExtension = "application/pdf"
    Case "docx"
        TypeSelonExtension = "application/vnd.openxmlformats-officedocument.wordprocessingml.document"
    Case "xlsx"
        TypeSelonExtension = "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet"
    Case "pptx"
        TypeSelonExtension = "application/vnd.openxmlformats-officedocument.presentationml.presentation"
    Case "doc"
        TypeSelonExtension = "application/msword"
    Case "xls"
        TypeSelonExtension = "application/vnd.ms-excel"
    Case "ppt"
        TypeSelonExtension = "application/vnd.ms-powerpoint"
    Case "odt"
        TypeSelonExtension = "application/vnd.oasis.opendocument.text"
    Case "zip"
        TypeSelonExtension = "application/zip"
    Case "rar"
        TypeSelonExtension = "application/vnd.rar"
    Case "7z"
        TypeSelonExtension = "application/x-7z-compressed"
    Case "exe"
        TypeSelonExtension = "application/x-msdownload"
    Case "msg"
        TypeSelonExtension = TYPE_MSG_OUTLOOK
    Case "png"
        TypeSelonExtension = "image/png"
    Case "jpg", "jpeg"
        TypeSelonExtension = "image/jpeg"
    Case "gif"
        TypeSelonExtension = "image/gif"
    Case "txt"
        TypeSelonExtension = "text/plain"
    Case "csv"
        TypeSelonExtension = "text/csv"
    Case "htm", "html"
        TypeSelonExtension = "text/html"
    Case "ics"
        TypeSelonExtension = "text/calendar"
    Case Else
        TypeSelonExtension = "application/octet-stream"
    End Select
End Function

' Nom d'un element Outlook joint : son titre (NOM_INCLUS_MAX caracteres au plus), sans les
' caracteres interdits dans un nom de fichier ni l'extension .msg ou .eml qu'il porte peut-etre,
' suivi de extension (".msg" ou ".eml").
Private Function NomElementInclus(ByVal titre As String, ByVal extension As String) As String
    Dim i As Long, c As String, s As String, code As Long
    If Len(titre) > NOM_INCLUS_MAX Then
        titre = Left$(titre, NOM_INCLUS_MAX)
        code = AscW(Right$(titre, 1))
        If code >= -10240 And code <= -9217 Then titre = Left$(titre, Len(titre) - 1) ' moitie de paire UTF-16
    End If
    For i = 1 To Len(titre)
        c = Mid$(titre, i, 1)
        If InStr("\/:*?""<>|", c) > 0 Or (AscW(c) >= 0 And AscW(c) < 32) Then c = "_"
        s = s & c
    Next i
    s = Trim$(s)
    If LCase$(Right$(s, 4)) = ".msg" Or LCase$(Right$(s, 4)) = ".eml" Then s = Trim$(Left$(s, Len(s) - 4))
    If Len(s) = 0 Then s = "element"
    NomElementInclus = s & extension
End Function

' Reunion : Outlook a deja transforme le message en element, on regenere le fichier iCalendar
' depuis le rendez-vous associe. Une demande est annoncee en method=REQUEST, une annulation en
' method=CANCEL : la classe du message fait foi (en enregistrant le rendez-vous, Outlook peut
' ecrire une autre METHOD dans le fichier). Les reponses (accepte, refuse...) n'en ont pas.
Private Sub PreparerInvitation(ByVal item As Object, ByRef contenu As ContenuMessage, ByRef budget As Double)
    Dim rdv As Object, p As PartieAExporter, estime As Double, methode As String
    On Error GoTo Echec
    methode = MethodeReunion(item.MessageClass)
    If Len(methode) = 0 Then Exit Sub
    Set rdv = item.GetAssociatedAppointment(False)    ' False : rien n'est ajoute au calendrier
    If rdv Is Nothing Then GoTo Echec
    p.Nom = "invitation.ics"
    p.TypeMime = "text/calendar; method=" & methode & "; charset=utf-8"
    p.CheminTemp = DossierTemp() & "\" & Hexa(16) & ".ics"
    rdv.SaveAs p.CheminTemp, ENREGISTRER_ICAL
    estime = TaillePartie(p)
    If estime > budget Then
        SupprimerFichier p.CheminTemp
        NoterIgnoree contenu, "invitation.ics", "taille"
        Exit Sub
    End If
    budget = budget - estime
    contenu.Parties(contenu.NbParties) = p
    contenu.NbParties = contenu.NbParties + 1
    Exit Sub
Echec:
    SupprimerFichier p.CheminTemp                     ' copie partielle eventuelle
    NoterIgnoree contenu, "invitation.ics", "erreur"
End Sub

' METHOD iCalendar d'apres la classe du message de reunion ; "" s'il n'y a pas de fichier a joindre.
Private Function MethodeReunion(ByVal classe As String) As String
    If classe Like "IPM.Schedule.Meeting.Request*" Then
        MethodeReunion = "REQUEST"
    ElseIf classe Like "IPM.Schedule.Meeting.Canceled*" Then
        MethodeReunion = "CANCEL"
    Else
        MethodeReunion = ""
    End If
End Function

Private Sub EcrirePiece(ByVal flux As Object, ByVal frontiere As String, ByRef p As PartieAExporter)
    EcrireTexte flux, "--" & frontiere & vbCrLf
    EcrireTexte flux, "Content-Type: " & p.TypeMime & vbCrLf
    If p.EnLigne Then
        EcrireTexte flux, "Content-Disposition: inline; filename=" & NomParametre(p.Nom) & vbCrLf
    Else
        EcrireTexte flux, "Content-Disposition: attachment; filename=" & NomParametre(p.Nom) & vbCrLf
    End If
    If Len(p.ContentId) > 0 Then EcrireTexte flux, "Content-ID: <" & p.ContentId & ">" & vbCrLf
    If p.Inclus Then
        ' Message ecrit par EcrireMessage : lignes CRLF, en UTF-8, termine par sa frontiere de fin et
        ' un CRLF. Copie tel quel (une partie message/rfc822 ne peut pas etre en base64).
        EcrireTexte flux, "Content-Transfer-Encoding: 8bit" & vbCrLf & vbCrLf
        EcrireTexte flux, LireFichierUtf8(p.CheminTemp)
    Else
        EcrireTexte flux, "Content-Transfer-Encoding: base64" & vbCrLf & vbCrLf
        EcrireTexte flux, Base64Fichier(p.CheminTemp) & vbCrLf
    End If
End Sub

' Supprime les copies de travail des parties de contenu. Ne leve jamais d'erreur.
Private Sub NettoyerTemporaires(ByRef contenu As ContenuMessage)
    Dim i As Long
    On Error Resume Next
    For i = 0 To contenu.NbParties - 1
        SupprimerFichier contenu.Parties(i).CheminTemp
    Next i
End Sub

' Supprime les copies de travail de plus d'un jour restees dans DossierTemp (un .msg qu'Outlook
' tenait encore ouvert, une capture coupee par la fermeture d'Outlook), et dans %TEMP%\SupMail ou
' les mettaient les versions d'avant tmp\ (a retirer quand plus aucune copie n'y reste). Ne leve
' jamais d'erreur.
Private Sub NettoyerDossierTemp()
    Dim racineTemp As String
    On Error Resume Next
    NettoyerCopiesAnciennes DossierTemp()
    racineTemp = VariableEnvironnement("TEMP")
    If Len(racineTemp) > 0 Then NettoyerCopiesAnciennes racineTemp & "\SupMail"   ' pas \SupMail seul
End Sub

' Supprime les copies de travail de plus d'un jour du dossier (absent : rien). Seuls les noms que
' la macro donne sont touches. Ne leve jamais d'erreur.
Private Sub NettoyerCopiesAnciennes(ByVal chemin As String)
    Dim dossier As Object, f As Object, anciens As Object, p As Variant
    On Error Resume Next
    Set dossier = Fso().GetFolder(chemin)
    If Err.Number <> 0 Then Exit Sub
    Set anciens = CreateObject("Scripting.Dictionary")  ' liste d'abord : pas de suppression en parcours
    For Each f In dossier.Files
        If EstCopieDeTravail(f.Name) And f.DateLastModified < Now - 1 Then anciens(f.Path) = True
    Next f
    For Each p In anciens.Keys
        SupprimerFichier p
    Next p
End Sub

' Nom d'une copie de travail de la macro : 16 chiffres hexadecimaux puis .bin, .msg, .eml ou .ics.
Private Function EstCopieDeTravail(ByVal nom As String) As Boolean
    Dim i As Long, ext As String
    EstCopieDeTravail = False
    If Len(nom) <> 20 Then Exit Function
    ext = LCase$(Right$(nom, 4))
    If ext <> ".bin" And ext <> ".msg" And ext <> ".eml" And ext <> ".ics" Then Exit Function
    For i = 1 To 16
        If InStr(1, "0123456789abcdef", Mid$(nom, i, 1), vbTextCompare) = 0 Then Exit Function
    Next i
    EstCopieDeTravail = True
End Function

' -----------------------------------------------------------------------------
' Encodages
' -----------------------------------------------------------------------------

' Base64 d'un tableau d'octets, lignes coupees par MSXML (LF remplace par CRLF).
Private Function Base64Octets(ByRef octets As Variant) As String
    Dim doc As Object, el As Object
    If IsNull(octets) Or IsEmpty(octets) Then
        Base64Octets = ""
        Exit Function
    End If
    Set doc = CreateObject("MSXML2.DOMDocument.6.0")
    Set el = doc.createElement("b64")
    el.DataType = "bin.base64"
    el.nodeTypedValue = octets
    Base64Octets = Replace(el.Text, vbLf, vbCrLf)
End Function

' Octets UTF-8 d'une chaine (sans BOM) ; Null si la chaine est vide.
Private Function Utf8Octets(ByVal s As String) As Variant
    Dim st As Object
    If Len(s) = 0 Then
        Utf8Octets = Null
        Exit Function
    End If
    Set st = CreateObject("ADODB.Stream")
    st.Type = FLUX_TEXTE
    st.Charset = "utf-8"
    st.Open
    st.WriteText s
    st.Position = 0
    st.Type = FLUX_BINAIRE
    st.Position = 3                                     ' saute le BOM
    Utf8Octets = st.Read
    st.Close
End Function

Private Function Base64Utf8(ByVal s As String) As String
    Base64Utf8 = Base64Octets(Utf8Octets(s))
End Function

Private Function Base64Fichier(ByVal chemin As String) As String
    Dim st As Object
    Set st = CreateObject("ADODB.Stream")
    st.Type = FLUX_BINAIRE
    st.Open
    st.LoadFromFile chemin
    If st.Size = 0 Then
        Base64Fichier = ""
    Else
        Base64Fichier = Base64Octets(st.Read)
    End If
    st.Close
End Function

Private Function EstAscii(ByVal s As String) As Boolean
    Dim i As Long
    For i = 1 To Len(s)
        If AscW(Mid$(s, i, 1)) < 32 Or AscW(Mid$(s, i, 1)) > 126 Then
            EstAscii = False
            Exit Function
        End If
    Next i
    EstAscii = True
End Function

' Mot encode RFC 2047 si le texte n'est pas en ASCII, sinon le texte tel quel.
Private Function MotEncodeEntete(ByVal s As String) As String
    If EstAscii(s) Then
        MotEncodeEntete = s
    Else
        MotEncodeEntete = "=?UTF-8?B?" & Replace(Replace(Base64Utf8(s), vbCrLf, ""), vbLf, "") & "?="
    End If
End Function

' Nom affiche pour From : entre guillemets s'il est en ASCII, mot encode sinon.
Private Function PhraseEntete(ByVal s As String) As String
    If EstAscii(s) Then
        PhraseEntete = """" & Replace(Replace(s, "\", "\\"), """", "\""") & """"
    Else
        PhraseEntete = MotEncodeEntete(s)
    End If
End Function

' Valeur du parametre filename : "nom" en ASCII, "=?UTF-8?B?...?=" sinon.
Private Function NomParametre(ByVal nom As String) As String
    If EstAscii(nom) Then
        NomParametre = """" & Replace(Replace(nom, "\", "\\"), """", "\""") & """"
    Else
        NomParametre = """" & MotEncodeEntete(nom) & """"
    End If
End Function

' Nom de piece jointe pour un en-tete X-SupMail-PJ-Ignoree (ASCII, sans ';').
Private Function NomAscii(ByVal nom As String) As String
    NomAscii = Replace(MotEncodeEntete(nom), ";", ",")
End Function

' -----------------------------------------------------------------------------
' Fichiers et utilitaires
' -----------------------------------------------------------------------------

' Flux texte UTF-8 ouvert, ou le message est ecrit morceau par morceau (jamais une seule chaine VBA :
' la concatenation est quadratique). SauverSansBom l'enregistre puis le ferme.
Private Function NouveauFluxTexte() As Object
    Dim st As Object
    Set st = CreateObject("ADODB.Stream")
    st.Type = FLUX_TEXTE
    st.Charset = "utf-8"
    st.Open
    Set NouveauFluxTexte = st
End Function

Private Sub EcrireTexte(ByVal flux As Object, ByVal s As String)
    If Len(s) > 0 Then flux.WriteText s
End Sub

' Ecrit un texte dans un fichier, en UTF-8 sans BOM (le fichier est remplace).
Private Sub EcrireFichierUtf8(ByVal chemin As String, ByVal texte As String)
    Dim st As Object
    Set st = CreateObject("ADODB.Stream")
    st.Type = FLUX_TEXTE
    st.Charset = "utf-8"
    st.Open
    st.WriteText texte
    SauverSansBom st, chemin
End Sub

Private Function LireFichierUtf8(ByVal chemin As String) As String
    Dim st As Object
    Set st = CreateObject("ADODB.Stream")
    st.Type = FLUX_TEXTE
    st.Charset = "utf-8"
    st.Open
    st.LoadFromFile chemin
    LireFichierUtf8 = st.ReadText
    st.Close
End Function

' Copie le flux texte (UTF-8 avec BOM) dans un fichier binaire sans les 3 octets du BOM.
Private Sub SauverSansBom(ByVal flux As Object, ByVal chemin As String)
    Dim sortie As Object
    flux.Position = 0
    flux.Type = FLUX_BINAIRE
    flux.Position = 3
    Set sortie = CreateObject("ADODB.Stream")
    sortie.Type = FLUX_BINAIRE
    sortie.Open
    flux.CopyTo sortie
    sortie.SaveToFile chemin, ECRASER
    sortie.Close
    flux.Close
End Sub

' Les chemins passent tous par des objets COM (Unicode) : Environ$, Dir, MkDir, Name, Kill,
' FileLen et Open utilisent la page de code ANSI et echouent si le nom d'utilisateur Windows
' contient un caractere hors de cette page.

' Variable d'environnement lue par WScript.Shell (Unicode) ; Environ$ en secours.
Private Function VariableEnvironnement(ByVal nom As String) As String
    Dim v As String
    On Error Resume Next
    v = CreateObject("WScript.Shell").ExpandEnvironmentStrings("%" & nom & "%")
    If Len(v) = 0 Or v = "%" & nom & "%" Then v = Environ$(nom)
    VariableEnvironnement = v
End Function

' Scripting.FileSystemObject, cree une fois : dossiers, tailles, renommages et suppressions.
Private Function Fso() As Object
    If fsoPartage Is Nothing Then Set fsoPartage = CreateObject("Scripting.FileSystemObject")
    Set Fso = fsoPartage
End Function

' Dossier de donnees, calcule une fois. Erreur 76 (chemin introuvable) si LOCALAPPDATA manque.
Private Function DossierBase() As String
    Dim racine As String
    If Len(dossierBaseCalcule) = 0 Then
        If Len(DOSSIER_DONNEES) > 0 Then
            dossierBaseCalcule = DOSSIER_DONNEES
        Else
            racine = VariableEnvironnement("LOCALAPPDATA")
            If Len(racine) > 0 Then dossierBaseCalcule = racine & "\SupMail"
        End If
    End If
    If Len(dossierBaseCalcule) = 0 Then Err.Raise 76
    DossierBase = dossierBaseCalcule
End Function

' Cree SupMail\, depot\ et journal\ si besoin ; renvoie le chemin du depot.
Private Function PreparerDossiers() As String
    CreerDossier DossierBase()
    CreerDossier DossierBase() & "\depot"
    CreerDossier DossierBase() & "\journal"
    PreparerDossiers = DossierBase() & "\depot"
End Function

' Copies de travail : tmp\ du dossier de donnees (tout reste dans le dossier de SupMail), cree si
' besoin. supmail ne lit que depot\ : il ne voit jamais ces copies. Erreur 76 comme DossierBase.
Private Function DossierTemp() As String
    CreerDossier DossierBase()
    DossierTemp = DossierBase() & "\tmp"
    CreerDossier DossierTemp
End Function

Private Sub CreerDossier(ByVal chemin As String)
    On Error Resume Next
    If Not Fso().FolderExists(chemin) Then Fso().CreateFolder chemin
End Sub

' Taille d'un fichier, en octets.
Private Function TailleFichier(ByVal chemin As String) As Double
    TailleFichier = Fso().GetFile(chemin).Size
End Function

' Renomme un fichier dans son dossier (erreur si le nouveau nom existe deja).
Private Sub RenommerFichier(ByVal chemin As String, ByVal nouveauNom As String)
    Dim fichier As Object
    Set fichier = Fso().GetFile(chemin)
    fichier.Name = nouveauNom
End Sub

' Supprime un fichier de la macro (.tmp, copie de travail) s'il existe ; ne leve jamais d'erreur.
' DeleteFile de FileSystemObject ne touche qu'au disque. Le controle statique du depot (voir
' GUIDE_ACTIVATION.md) refuse toute suppression, tout deplacement et tout enregistrement d'un
' element Outlook, ainsi que les appels de methode par leur nom : DeleteFile y passe.
Private Sub SupprimerFichier(ByVal chemin As String)
    On Error Resume Next
    If Len(chemin) = 0 Then Exit Sub
    If Fso().FileExists(chemin) Then Fso().DeleteFile chemin, True
End Sub

' AAAAMMJJ-HHMMSS-xxxxxxxx.eml, heure UTC de la capture (secondes comprises : l'ordre des noms
' suit l'ordre d'arrivee).
Private Function NomFichier(ByVal pa As Object) As String
    Dim u As Date
    u = LocalVersUtc(pa, Now)
    NomFichier = Year(u) & Deux(Month(u)) & Deux(Day(u)) & "-" & Deux(Hour(u)) & Deux(Minute(u)) _
                 & Deux(Second(u)) & "-" & Hexa(8) & ".eml"
End Function

Private Function ProprieteTexte(ByVal pa As Object, ByVal propriete As String) As String
    Dim v As Variant
    On Error Resume Next
    v = pa.GetProperty(propriete)
    If Err.Number <> 0 Or IsEmpty(v) Or IsNull(v) Then
        ProprieteTexte = ""
    Else
        ProprieteTexte = CStr(v)
    End If
End Function

' Propriete booleenne MAPI ; False si elle manque.
Private Function ProprieteVraie(ByVal pa As Object, ByVal propriete As String) As Boolean
    Dim v As Variant
    ProprieteVraie = False
    On Error GoTo Absente
    v = pa.GetProperty(propriete)
    If VarType(v) = vbBoolean Then ProprieteVraie = v
    Exit Function
Absente:
    ProprieteVraie = False
End Function

' Valeur sur une seule ligne (CR et LF remplaces par des espaces) : une valeur venue de
' l'expediteur ne doit pas pouvoir ajouter un en-tete.
Private Function UneLigne(ByVal s As String) As String
    UneLigne = Trim$(Replace(Replace(s, vbCr, " "), vbLf, " "))
End Function

Private Function Deux(ByVal n As Long) As String
    Deux = Right$("0" & CStr(n), 2)
End Function

' n chiffres hexadecimaux minuscules au hasard.
Private Function Hexa(ByVal n As Long) As String
    Dim s As String
    If Not hasardInitialise Then
        Randomize
        hasardInitialise = True
    End If
    Do While Len(s) < n
        s = s & LCase$(Right$("000" & Hex$(Int(Rnd * 65536)), 4))
    Loop
    Hexa = Left$(s, n)
End Function

' Ligne dans journal\capture.log, en UTF-8, heure locale. Jamais d'objet, d'expediteur ni de
' contenu. ADODB.Stream n'a pas de mode ajout : le journal (quelques lignes par jour) est relu,
' complete puis reecrit ; s'il ne peut pas etre relu, il n'est pas ecrase.
Private Sub Journaliser(ByVal message As String)
    Dim st As Object, chemin As String, maintenant As Date
    On Error Resume Next
    CreerDossier DossierBase()
    CreerDossier DossierBase() & "\journal"
    chemin = DossierBase() & "\journal\capture.log"
    If Len(chemin) = 0 Then Exit Sub
    maintenant = Now
    Set st = CreateObject("ADODB.Stream")
    st.Type = FLUX_BINAIRE
    st.Open
    If Fso().FileExists(chemin) Then
        Err.Clear
        st.LoadFromFile chemin
        If Err.Number <> 0 Then Exit Sub
    End If
    st.Position = st.Size
    st.Write Utf8Octets(Year(maintenant) & "-" & Deux(Month(maintenant)) & "-" & Deux(Day(maintenant)) & " " _
                        & Deux(Hour(maintenant)) & ":" & Deux(Minute(maintenant)) & ":" _
                        & Deux(Second(maintenant)) & " " & message & vbCrLf)
    st.SaveToFile chemin, ECRASER
    st.Close
End Sub
