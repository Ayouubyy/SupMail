<#
.SYNOPSIS
    Exécute sous VBScript les fonctions de la macro Outlook qui n'ont pas besoin d'Outlook.

.DESCRIPTION
    La macro (capture\SupMailCapture.bas) ne tourne que dans Outlook. Ses fonctions pures
    (nettoyage des en-têtes, heure UTC à la seconde, dates, type selon l'extension, noms) et ses
    fonctions de fichiers (dossiers, copies de travail, écriture UTF-8, renommage, journal) sont
    copiés depuis le .bas, adaptés à VBScript (types et suffixes $ retirés) puis exécutés par
    cscript sur les cas écrits plus bas. Le code vérifié est donc celui du module, pas une copie
    réécrite à la main ; les objets COM (FileSystemObject, ADODB.Stream, WScript.Shell) sont les
    mêmes que sous Outlook.

    Rien n'est installé. Le dossier de données est simulé dans un dossier temporaire dont le nom
    sort de la page de code ANSI (comme un nom d'utilisateur Windows en arabe), supprimé à la fin.
    Code de sortie : 0 si tout passe, 1 sinon, 2 si cscript (VBScript, composant facultatif de
    Windows) est introuvable.

.EXAMPLE
    powershell -ExecutionPolicy Bypass -File tests\macro\verifier-macro.ps1
#>
$ErrorActionPreference = 'Stop'

$racine = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$bas = [IO.File]::ReadAllText((Join-Path $racine 'capture\SupMailCapture.bas'))

$cscript = Get-Command cscript.exe -ErrorAction SilentlyContinue
if ($null -eq $cscript) {
    Write-Output 'verifier-macro : cscript introuvable (VBScript desactive sur ce Windows), rien verifie.'
    exit 2
}

# Fonctions reprises du module (avec les constantes et variables du module).
$noms = 'NettoyerEntetes', 'NomChampValide', 'LocalVersUtc', 'DateRfc5322', 'DateIso', 'Deux',
        'TypeSelonExtension', 'NomElementInclus', 'EstAdresseSmtp', 'EstCopieDeTravail',
        'NettoyerDossierTemp', 'NettoyerCopiesAnciennes', 'DossierTemp', 'DossierBase', 'VariableEnvironnement', 'CreerDossier', 'Fso',
        'TailleFichier', 'RenommerFichier', 'SupprimerFichier', 'EcrireFichierUtf8', 'LireFichierUtf8',
        'SauverSansBom', 'Utf8Octets', 'Journaliser'

# VBA -> VBScript : pas de types (As ...), pas de suffixe $ ni #, un tableau se declare sans (),
# Next sans nom de compteur.
function VersVbs([string]$code) {
    $code = [regex]::Replace($code, '(?m)^\s*Dim\s.*$', { param($m) $m.Value -replace '(\w+)\(\)', '$1' })
    $code = $code -replace '(?m)^([ \t]*Next)[ \t]+\w+', '$1'
    $code = $code -replace '[ \t]+As[ \t]+\w+', ''
    $code = $code -replace '\b(Left|Right|Mid|Trim|RTrim|LTrim|LCase|UCase|Hex|Environ)\$', '$1'
    return $code -replace '(\d)#', '$1'
}

$morceaux = New-Object System.Collections.Generic.List[string]
$morceaux.Add('Option Explicit')
foreach ($m in [regex]::Matches($bas, '(?m)^Private Const .*$')) { $morceaux.Add((VersVbs $m.Value)) }
foreach ($m in [regex]::Matches($bas, '(?m)^Private (\w+) As \w+\r?$')) { $morceaux.Add('Dim ' + $m.Groups[1].Value) }
$morceaux.Add('Set fsoPartage = Nothing')
foreach ($nom in $noms) {
    $m = [regex]::Match($bas, "(?ms)^Private (Function|Sub) $nom\b.*?^End \1\r?$")
    if (-not $m.Success) { throw "verifier-macro : $nom introuvable dans SupMailCapture.bas" }
    $morceaux.Add((VersVbs $m.Value))
}

# Cas verifies. ASCII seulement (cscript lit le fichier dans la page de code Windows) : les
# caracteres hors ASCII passent par ChrW.
$cas = @'
Dim nbVerifs, nbEchecs
nbVerifs = 0
nbEchecs = 0

Function Montrer(v)
    Montrer = Replace(Replace(Replace(CStr(v), vbCr, "<CR>"), vbLf, "<LF>"), vbTab, "<TAB>")
End Function

Sub Verifier(nom, obtenu, attendu)
    nbVerifs = nbVerifs + 1
    If CStr(obtenu) <> CStr(attendu) Then
        nbEchecs = nbEchecs + 1
        WScript.Echo "ECHEC " & nom & vbCrLf & "  obtenu  : " & Montrer(obtenu) & vbCrLf _
                     & "  attendu : " & Montrer(attendu)
    End If
End Sub

' Outlook (PropertyAccessor.LocalTimeToUTC) rend une heure a la minute ; un peu de bruit en plus.
Class FauxPa
    Public Minutes
    Public Function LocalTimeToUTC(d)
        LocalTimeToUTC = DateAdd("n", -Minutes, d) + 0.4 / 86400
    End Function
End Class

Dim brut, typeOrigine, aFrom, pa, d, x119

' --- En-tetes : banniere, lignes vides ou blanches du debut, forme "Nom : v", champs retires.
'     Meme sortie que test_capture_macro_entetes_banniere (tests/test_capture_macro.c).
brut = vbCrLf & "   " & vbCrLf & vbTab & "suite orpheline" & vbCrLf _
     & "Microsoft Mail Internet Headers Version 2.0" & vbCrLf _
     & "Received: from mx.supcom.tn (10.0.0.5) by srv.supcom.tn; Thu, 19 Nov 2026" & vbCrLf _
     & " 13:05:02 +0000" & vbCrLf _
     & "From : Scolarite SUP'COM <scolarite@supcom.tn>" & vbCrLf _
     & "To: etudiant@supcom.tn" & vbCrLf _
     & "Subject: Convocation" & vbCrLf _
     & "Date: Thu, 19 Nov 2026 13:05:00 +0000" & vbCrLf _
     & "Message-ID: <f-banniere@supcom.tn>" & vbCrLf _
     & "MIME-Version: 1.0" & vbCrLf _
     & "Content-Type: multipart/mixed;" & vbCrLf _
     & vbTab & "boundary=""orig""" & vbCrLf _
     & "Content-Transfer-Encoding: 7bit" & vbCrLf _
     & "X-SupMail-Recu: Mon, 1 Jan 2001 00:00:00 +0000" & vbCrLf _
     & vbCrLf & "Corps: jamais lu" & vbCrLf
Verifier "en-tetes nettoyes", NettoyerEntetes(brut, typeOrigine, aFrom), _
      "Received: from mx.supcom.tn (10.0.0.5) by srv.supcom.tn; Thu, 19 Nov 2026" & vbCrLf _
    & " 13:05:02 +0000" & vbCrLf _
    & "From: Scolarite SUP'COM <scolarite@supcom.tn>" & vbCrLf _
    & "To: etudiant@supcom.tn" & vbCrLf _
    & "Subject: Convocation" & vbCrLf _
    & "Date: Thu, 19 Nov 2026 13:05:00 +0000" & vbCrLf _
    & "Message-ID: <f-banniere@supcom.tn>" & vbCrLf
Verifier "Content-Type d'origine", typeOrigine, "multipart/mixed; boundary=""orig"""
Verifier "From garde", aFrom, True
Verifier "sans From", NettoyerEntetes("Subject: x" & vbCrLf & vbCrLf, typeOrigine, aFrom) & aFrom, _
         "Subject: x" & vbCrLf & False
Verifier "banniere seule", NettoyerEntetes("Microsoft Mail Internet Headers Version 2.0" & vbCrLf, _
         typeOrigine, aFrom), ""

' --- Heure locale -> UTC, secondes gardees (decalage du fuseau arrondi au quart d'heure).
Set pa = New FauxPa
d = DateSerial(2026, 11, 19) + TimeSerial(14, 39, 17)
pa.Minutes = 60
Verifier "UTC+1", DateIso(LocalVersUtc(pa, d)), "2026-11-19T13:39:17Z"
pa.Minutes = 345
Verifier "UTC+5:45", DateIso(LocalVersUtc(pa, d)), "2026-11-19T08:54:17Z"
pa.Minutes = -210
Verifier "UTC-3:30", DateIso(LocalVersUtc(pa, d)), "2026-11-19T18:09:17Z"
pa.Minutes = 60
Verifier "veille", DateIso(LocalVersUtc(pa, DateSerial(2026, 1, 1) + TimeSerial(0, 0, 59))), _
         "2025-12-31T23:00:59Z"

' --- Dates ecrites.
Verifier "date RFC 5322", DateRfc5322(DateSerial(2026, 11, 19) + TimeSerial(13, 5, 30)), _
         "Thu, 19 Nov 2026 13:05:30 +0000"
Verifier "date RFC 5322, jour a un chiffre", DateRfc5322(DateSerial(2026, 3, 1) + TimeSerial(0, 0, 7)), _
         "Sun, 1 Mar 2026 00:00:07 +0000"

' --- Type annonce d'apres l'extension.
Verifier "type pdf", TypeSelonExtension("Rapport.PDF"), "application/pdf"
Verifier "type jpeg", TypeSelonExtension("photo.jpeg"), "image/jpeg"
Verifier "type docx", TypeSelonExtension("td.docx"), _
         "application/vnd.openxmlformats-officedocument.wordprocessingml.document"
Verifier "type double extension", TypeSelonExtension("devoir.pdf.exe"), "application/x-msdownload"
Verifier "type inconnu", TypeSelonExtension("archive.tar.gz"), "application/octet-stream"
Verifier "type sans extension", TypeSelonExtension("LISEZMOI"), "application/octet-stream"

' --- Nom d'un element Outlook joint.
Verifier "nom element", NomElementInclus("TR: Convocation", ".eml"), "TR_ Convocation.eml"
Verifier "nom element .msg", NomElementInclus("  a/b\c" & vbTab & "  .msg", ".eml"), "a_b_c_.eml"
Verifier "nom element vide", NomElementInclus("", ".msg"), "element.msg"
x119 = String(119, "x")
Verifier "nom element coupe", NomElementInclus(x119 & ChrW(&HD83D) & ChrW(&HDE00) & "fin", ".eml"), _
         x119 & ".eml"

' --- Adresses.
Verifier "SMTP", EstAdresseSmtp("etudiant@supcom.tn"), True
Verifier "X500", EstAdresseSmtp("/O=EXCHANGELABS/OU=GROUP/CN=RECIPIENTS/CN=x@y"), False
Verifier "blanc", EstAdresseSmtp("a b@supcom.tn"), False
Verifier "chevrons", EstAdresseSmtp("<a@supcom.tn>"), False
Verifier "partie locale vide", EstAdresseSmtp("@supcom.tn"), False

' --- Copies de plus d'un jour (posees par ce script) : retirees de <donnees>\tmp et de l'ancien
'     %TEMP%\SupMail des versions d'avant tmp\ ; une copie recente et un autre nom restent. Puis
'     tmp\ est retire, pour que la creation par DossierTemp soit verifiee plus bas.
Dim ancien
ancien = CreateObject("WScript.Shell").ExpandEnvironmentStrings("%TEMP%") & "\SupMail\"
NettoyerDossierTemp
Verifier "vieille copie de tmp retiree", Fso().FileExists(WScript.Arguments(0) & "\SupMail\tmp\00000000000000aa.eml"), False
Verifier "vieille copie de %TEMP% retiree", Fso().FileExists(ancien & "0123456789abcdef.msg"), False
Verifier "copie recente gardee", Fso().FileExists(ancien & "fedcba9876543210.bin"), True
Verifier "autre nom garde", Fso().FileExists(ancien & "autre.msg"), True
Fso().DeleteFolder WScript.Arguments(0) & "\SupMail\tmp", True

' --- Copies de travail : noms reconnus, et dossier <donnees>\tmp (pas %TEMP%).
Verifier "copie .msg", EstCopieDeTravail("0123456789abcdef.msg"), True
Verifier "copie .ICS", EstCopieDeTravail("0123456789ABCDEF.ICS"), True
Verifier "pas hexa", EstCopieDeTravail("0123456789abcdeg.bin"), False
Verifier "capture", EstCopieDeTravail("20261119-130530-1234abcd.eml"), False
Verifier "dossier des copies", DossierTemp(), WScript.Arguments(0) & "\SupMail\tmp"
Verifier "dossier des copies cree", Fso().FolderExists(WScript.Arguments(0) & "\SupMail\tmp"), True

' --- Fichiers sous un chemin hors de la page de code ANSI (LOCALAPPDATA simule) : ecriture UTF-8
'     sans BOM, relecture, renommage, suppression, journal.
Dim f, base
base = WScript.Arguments(0) & "\SupMail"
f = base & "\tmp\0123456789abcdef.eml"
EcrireFichierUtf8 f, "Subject: " & ChrW(233) & vbCrLf
Verifier "taille UTF-8 sans BOM", TailleFichier(f), 13
Verifier "relu", LireFichierUtf8(f), "Subject: " & ChrW(233) & vbCrLf
RenommerFichier f, "renomme.eml"
Verifier "renomme", Fso().FileExists(base & "\tmp\renomme.eml") And Not Fso().FileExists(f), True
SupprimerFichier base & "\tmp\renomme.eml"
Verifier "supprime", Fso().FileExists(base & "\tmp\renomme.eml"), False
' Deux lignes "AAAA-MM-JJ HH:MM:SS message" : la seconde s'ajoute a la premiere.
Journaliser "essai 1"
Journaliser "essai 2"
f = LireFichierUtf8(base & "\journal\capture.log")
Verifier "journal", Len(f) = 58 And Mid(f, 20, 10) = " essai 1" & vbCrLf And Right(f, 10) = " essai 2" & vbCrLf, True

If nbEchecs > 0 Then
    WScript.Echo "verifier-macro : " & nbEchecs & " echec(s) sur " & nbVerifs
    WScript.Quit 1
End If
WScript.Echo "verifier-macro : OK (" & nbVerifs & " verifications)"
WScript.Quit 0
'@
$morceaux.Add($cas)

$travail = Join-Path ([IO.Path]::GetTempPath()) ('supmail-macro-' + [Guid]::NewGuid().ToString('N'))
# « données-علي » : hors de toute page de code ANSI d'Europe occidentale.
$local = Join-Path $travail ('donn' + [char]0xE9 + 'es-' + [char]0x0639 + [char]0x0644 + [char]0x064A)
New-Item -ItemType Directory -Path $local, (Join-Path $travail 'temp') | Out-Null
# Copies de travail pour NettoyerDossierTemp : trois d'il y a deux jours, une recente.
$copies = @{ (Join-Path $local 'SupMail\tmp\00000000000000aa.eml') = (Get-Date).AddDays(-2)
             (Join-Path $travail 'temp\SupMail\0123456789abcdef.msg') = (Get-Date).AddDays(-2)
             (Join-Path $travail 'temp\SupMail\autre.msg') = (Get-Date).AddDays(-2)
             (Join-Path $travail 'temp\SupMail\fedcba9876543210.bin') = Get-Date }
foreach ($f in $copies.Keys) {
    New-Item -ItemType File -Force -Path $f | Out-Null
    (Get-Item -LiteralPath $f).LastWriteTime = $copies[$f]
}
$vbs = Join-Path $travail 'macro.vbs'
# Fins de ligne CRLF partout (le .bas peut etre en LF selon la copie de travail).
$texte = (($morceaux -join "`n") -replace "`r", '') -replace "`n", "`r`n"
[IO.File]::WriteAllText($vbs, $texte, [Text.Encoding]::ASCII)

# Dossier de donnees et TEMP simules pour cscript seulement. cscript ecrit ses erreurs sur stderr :
# elles sont gardees dans la sortie, sans arreter ce script.
$avant = @{ LOCALAPPDATA = $env:LOCALAPPDATA; TEMP = $env:TEMP }
try {
    $env:LOCALAPPDATA = $local
    $env:TEMP = Join-Path $travail 'temp'
    $ErrorActionPreference = 'Continue'
    $sortie = & $cscript.Source //nologo $vbs $env:LOCALAPPDATA 2>&1
    $code = $LASTEXITCODE
} finally {
    $env:LOCALAPPDATA = $avant.LOCALAPPDATA
    $env:TEMP = $avant.TEMP
    Remove-Item -Recurse -Force -LiteralPath $travail -ErrorAction SilentlyContinue
}
$sortie | ForEach-Object { Write-Output "$_" }
# Une erreur de compilation VBScript n'ecrit pas la ligne OK.
if ($code -ne 0 -or -not ($sortie -match '^verifier-macro : OK')) { exit 1 }
exit 0
