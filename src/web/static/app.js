"use strict";
/*
 * app.js — tableau de bord de SupMail (servi par src/web/serveur.c, intégré au programme).
 *
 * Quatre blocs (Nouveautés, À faire, À vérifier, Quarantaine), un panneau de détail et la liste
 * complète des e-mails, sur l'API JSON du serveur local (contrat : README, « Tableau de bord »).
 *
 * Règles de sécurité (politique CSP du serveur : script-src 'self', style-src 'self') :
 *   - les données ne sont insérées qu'avec textContent et createElement, jamais par une voie qui
 *     interprète du HTML ou du code (tests/test_ressources.c en tient la liste) ; aucun style en
 *     ligne ;
 *   - les caractères qui retournent le sens d'écriture (U+202A–U+202E, U+2066–U+2069), les
 *     caractères « tag » et de contrôle sont affichés sous forme visible « [U+202E] » ;
 *   - toute requête porte le jeton de la balise meta « jeton » dans X-SupMail-Jeton ;
 *   - un identifiant de l'API n'entre dans une adresse que s'il est un entier positif.
 *
 * Dates : l'API donne des dates ISO 8601 avec décalage ; elles sont affichées à l'heure de Tunis
 * (UTC+1, sans heure d'été), quel que soit le fuseau du navigateur.
 */
(function () {
  const ACTUALISATION_MS = 30000;
  const ANNONCE_MS = 6000;
  const DESARMEMENT_MS = 6000;
  const REVOCATION_MS = 30000;      /* adresse blob: du fichier .ics, gardée le temps du téléchargement */
  const DECALAGE_TUNIS_MS = 60 * 60000;
  const JOUR_MS = 86400000;
  const AN_MS = 365 * JOUR_MS;
  const TEXTE_MAX = 160;            /* titre et lieu d'un événement, en points de code (contrat) */

  const CATEGORIES_DEFAUT = [
    { nom: "COURS", libelle: "Cours" },
    { nom: "DEVOIR", libelle: "Devoir" },
    { nom: "EXAMEN", libelle: "Examen" },
    { nom: "ADMINISTRATION", libelle: "Administration" },
    { nom: "CLUB", libelle: "Club" },
    { nom: "EVENEMENT", libelle: "Événement" },
    { nom: "OPPORTUNITE", libelle: "Opportunité" },
    { nom: "PERSONNEL", libelle: "Personnel" },
    { nom: "PUBLICITE", libelle: "Publicité" },
    { nom: "SUSPECT", libelle: "Suspect" },
  ];
  const INCONNU = { nom: "INCONNU", libelle: "Non classé" };
  const STATUTS = { recu: "Reçu", traite: "Traité", a_verifier: "À vérifier", quarantaine: "Quarantaine" };
  const SOURCES = { regle: "classé par les règles", ia: "classé par l'IA", utilisateur: "classé par vous" };
  const TYPES_EVENEMENT = { examen: "Examen", devoir: "Devoir", atelier: "Atelier", autre: "Autre" };
  const SOURCES_EVENEMENT = {
    ics: "invitation (.ics)", texte: "date lue dans le texte de l'e-mail", utilisateur: "modifié par vous",
  };
  const PRIORITES = { haute: "Priorité haute", normale: "Priorité normale", basse: "Priorité basse" };
  const GRAVITES = { haute: "Élevée", moyenne: "Moyenne", basse: "Faible" };
  const VERDICTS = {
    sain: "Saine", suspect: "Suspecte", bloque: "Bloquée", non_inspectable: "Non inspectable",
    non_analyse: "Non analysée",
  };

  /* Règles des couches de sécurité (src/security/) : intitulé en français. Le détail de l'alerte,
   * déjà en français et sans donnée personnelle, est affiché à la suite. */
  const REGLES = {
    taille_email: "E-mail trop gros",
    eml_mal_forme: "Fichier e-mail illisible",
    mime_trop_profond: "Structure de l'e-mail trop imbriquée",
    mime_limite: "Structure de l'e-mail trop complexe",
    pj_trop_grosse: "Pièce jointe trop grosse",
    trop_de_pj: "Trop de pièces jointes",
    entetes_manquants: "En-têtes obligatoires absents",
    pj_non_analysee: "Pièce jointe non analysée",
    debit: "Trop d'e-mails en une minute",
    nom_bidi: "Nom de fichier trompeur",
    double_extension: "Double extension",
    extension_executable: "Fichier exécutable",
    contenu_executable: "Programme caché",
    zip_malforme: "Archive ZIP malformée",
    zip64: "Archive ZIP64 non prise en charge",
    zip_multivolume: "Archive en plusieurs volumes",
    zip_methode: "Compression inconnue",
    zip_ratio: "Bombe de décompression",
    zip_taille_totale: "Archive trop volumineuse une fois décompressée",
    zip_nb_fichiers: "Archive avec trop de fichiers",
    zip_imbrication: "Archives imbriquées",
    zip_chevauchement: "Archive piégée",
    zip_chemin: "Chemin dangereux dans l'archive",
    zip_depassement: "Archive piégée",
    zip_trop_gros: "Archive trop grosse pour être inspectée",
    zip_chiffre: "Archive chiffrée",
    macro_office: "Document avec macro",
    type_incoherent: "Type de fichier déguisé",
    non_inspectable: "Pièce jointe impossible à inspecter",
    objet_incorpore: "Fichier incorporé dans un document",
    message_trop_imbrique: "E-mails joints trop imbriqués",
    message_illisible: "E-mail joint illisible",
    injection: "Texte qui tente de manipuler le classement",
    texte_cache: "Texte caché",
    invisibles: "Caractères invisibles",
    confusables: "Lettres sosies",
    domaine_sosie: "Domaine sosie",
    faux_nom: "Nom d'expéditeur usurpé",
    usurpation: "Adresse de confiance usurpée",
    dmarc_echec: "Authentification DMARC en échec",
    spf_echec: "SPF en échec",
    dkim_echec: "Signature DKIM en échec",
    from_multiple: "Plusieurs expéditeurs",
    jetons_limite: "Trop de données personnelles à masquer",
  };

  const MOIS = ["janv.", "févr.", "mars", "avr.", "mai", "juin", "juil.", "août", "sept.", "oct.",
    "nov.", "déc."];
  const MOIS_LONGS = ["janvier", "février", "mars", "avril", "mai", "juin", "juillet", "août",
    "septembre", "octobre", "novembre", "décembre"];
  const JOURS = ["dim.", "lun.", "mar.", "mer.", "jeu.", "ven.", "sam."];
  const JOURS_LONGS = ["dimanche", "lundi", "mardi", "mercredi", "jeudi", "vendredi", "samedi"];

  const MESSAGES = {
    reseau: "SupMail ne répond pas : le programme est peut-être arrêté. Relancez « supmail tableau » " +
      "(ou « supmail surveiller »), puis réessayez.",
    jeton: "Cette page n'est plus valable : SupMail a été relancé depuis son ouverture. Rechargez la page.",
    format: "Réponse illisible du serveur.",
  };

  /* ---- État ---- */

  const etat = {
    jeton: "",
    categories: CATEGORIES_DEFAUT.slice(),
    tableau: null,
    empreintes: {},
    nouveautes: { visitePrecedente: null, base: null, maVisite: null },
    visite: "a_faire",            /* POST /api/visite : "a_faire", "en_cours" ou "faite" */
    actions: 0,
    arrete: false,
    minuterie: null,
    annonce: null,
    chargement: false,
    tableauCharge: false,
    vue: "tableau",
    liste: { statut: "", categorie: "", page: 1, pages: 1, numero: 0, chargee: false },
    detail: { id: null, origine: null, donnees: null, numero: 0 },
    /* Calendrier : mode, jour de référence (jours depuis 1970 à Tunis), période affichée, fiche. */
    cal: { mode: "mois", jour: null, periode: null, evenements: [], numero: 0, chargee: false, fiche: null,
      origine: null, edition: false },
    /* Réglages : valeurs du serveur (null tant qu'elles ne sont pas lues), clés lues au démarrage
     * seulement et celles modifiées depuis l'ouverture de la page, règles (brouillon : saisie de la
     * règle en cours de modification), journal. */
    reglages: { chargee: false, valeurs: null, limites: {}, numero: 0, auDemarrage: [], modifies: new Set(),
      regles: [], reglesAJour: false, numeroRegles: 0, edition: null, brouillon: null,
      alertes: { page: 1, pages: 1, numero: 0 } },
  };

  /* ---- Outils ---- */

  function $(id) {
    return document.getElementById(id);
  }

  function el(balise, classe, contenu) {
    const e = document.createElement(balise);
    if (classe) e.className = classe;
    if (contenu !== undefined && contenu !== null) e.textContent = contenu;
    return e;
  }

  function vider(e) {
    e.textContent = "";
  }

  function objet(v) {
    return v !== null && typeof v === "object" && !Array.isArray(v);
  }

  function tableau(v) {
    return Array.isArray(v) ? v : [];
  }

  function idValide(v) {
    return typeof v === "number" && Number.isSafeInteger(v) && v > 0;
  }

  function entierPositif(v) {
    return typeof v === "number" && Number.isSafeInteger(v) && v >= 0;
  }

  /* Espace insécable (« 3 e-mails », « 55 % ») ; écrit en échappement, comme tous les caractères
   * invisibles de ce fichier. */
  const NBSP = "\u00A0";

  const INVISIBLES = /[\u0000-\u0008\u000B-\u001F\u007F-\u009F\u202A-\u202E\u2066-\u2069\u{E0000}-\u{E007F}]/gu;

  /* Texte venu de l'API, prêt pour textContent : fins de ligne CR et CRLF ramenées à LF, puis
   * caractères de contrôle et de direction rendus visibles. */
  function texte(v) {
    if (v === null || v === undefined) return "";
    return String(v).replace(/\r\n?/g, "\n").replace(INVISIBLES, (c) =>
      "[U+" + c.codePointAt(0).toString(16).toUpperCase().padStart(4, "0") + "]");
  }

  /* Champ d'une ligne (objet, expéditeur, nom de pièce) : sauts de ligne remplacés par un espace. */
  function ligne(v) {
    return texte(v).replace(/[\r\n\t]+/g, " ").trim();
  }

  function pluriel(n, singulier, plurielForme) {
    return n + NBSP + (n > 1 ? plurielForme : singulier);
  }

  function deux(n) {
    return String(n).padStart(2, "0");
  }

  function majuscule(s) {
    return s ? s.charAt(0).toUpperCase() + s.slice(1) : s;
  }

  /* ---- Dates (heure de Tunis) ---- */

  const RE_DATE = /^(\d{4})-(\d{2})-(\d{2})(?:[T ](\d{2}):(\d{2})(?::(\d{2})(?:\.\d{1,9})?)?)?(Z|[+-]\d{2}:?\d{2})?$/;

  /* { jour, semaine, j, mo, a, h, mi, instant } à Tunis, ou null si la date est illisible. */
  function lireDate(iso) {
    if (typeof iso !== "string" || iso.length > 40) return null;
    const m = RE_DATE.exec(iso);
    if (!m) return null;
    const a = Number(m[1]), mo = Number(m[2]), j = Number(m[3]);
    const h = m[4] ? Number(m[4]) : 0, mi = m[5] ? Number(m[5]) : 0, s = m[6] ? Number(m[6]) : 0;
    if (a < 1970 || mo < 1 || mo > 12 || j < 1 || h > 23 || mi > 59 || s > 60) return null;
    if (j > new Date(Date.UTC(a, mo, 0)).getUTCDate()) return null;      /* 31 février… */
    let decalage = DECALAGE_TUNIS_MS;
    if (m[7] === "Z") {
      decalage = 0;
    } else if (m[7]) {
      const c = m[7].replace(":", "");
      const dh = Number(c.slice(1, 3)), dmi = Number(c.slice(3, 5));
      if (dh > 14 || dmi > 59) return null;
      decalage = (c[0] === "-" ? -1 : 1) * (dh * 60 + dmi) * 60000;
    }
    const instant = Date.UTC(a, mo - 1, j, h, mi, s) - decalage;
    return Number.isFinite(instant) ? aTunis(instant) : null;
  }

  function aTunis(instant) {
    const d = new Date(instant + DECALAGE_TUNIS_MS);
    return {
      instant,
      a: d.getUTCFullYear(), mo: d.getUTCMonth() + 1, j: d.getUTCDate(),
      h: d.getUTCHours(), mi: d.getUTCMinutes(), semaine: d.getUTCDay(),
      jour: Math.floor((instant + DECALAGE_TUNIS_MS) / JOUR_MS),
    };
  }

  function maintenant() {
    return aTunis(Date.now());
  }

  function heure(d) {
    return deux(d.h) + ":" + deux(d.mi);
  }

  /* « Aujourd'hui », « Demain », « Hier », sinon « jeu. 4 déc. » (année si elle diffère). */
  function jourCourt(d) {
    const n = maintenant();
    const ecart = d.jour - n.jour;
    if (ecart === 0) return "Aujourd'hui";
    if (ecart === 1) return "Demain";
    if (ecart === -1) return "Hier";
    return JOURS[d.semaine] + " " + d.j + " " + MOIS[d.mo - 1] + (d.a !== n.a ? " " + d.a : "");
  }

  /* « aujourd'hui à 09:12 », « hier à 18:20 », sinon « mardi 2 décembre 2025 à 18:20 ». */
  function dateLongue(d) {
    const n = maintenant();
    const ecart = d.jour - n.jour;
    let jour;
    if (ecart === 0) jour = "aujourd'hui";
    else if (ecart === -1) jour = "hier";
    else if (ecart === 1) jour = "demain";
    else jour = JOURS_LONGS[d.semaine] + " " + d.j + " " + MOIS_LONGS[d.mo - 1] + (d.a !== n.a ? " " + d.a : "");
    return jour + " à " + heure(d);
  }

  /* Date d'un e-mail dans une ligne : « 08:15 » aujourd'hui, sinon « hier », « 2 déc. »… */
  function dateLigne(d) {
    const n = maintenant();
    const ecart = d.jour - n.jour;
    if (ecart === 0) return heure(d);
    if (ecart === -1) return "hier";
    return d.j + " " + MOIS[d.mo - 1] + (d.a !== n.a ? " " + d.a : "");
  }

  function elementDate(iso, classe, format) {
    const d = lireDate(iso);
    const t = el("time", classe, d ? format(d) : "");
    if (d) {
      t.setAttribute("datetime", iso);
      t.title = majuscule(dateLongue(d));
    }
    return t;
  }

  /* Horaire d'un événement : « 09:00 – 11:00 », « Toute la journée », « 09:00 → ven. 5 déc. 11:00 ». */
  function horaire(evt, debut) {
    if (evt.journee === true) return "Toute la journée";
    const fin = lireDate(evt.fin);
    if (!fin || fin.instant <= debut.instant) return heure(debut);
    if (fin.jour === debut.jour) return heure(debut) + " – " + heure(fin);
    return heure(debut) + " → " + jourCourt(fin) + " " + heure(fin);
  }

  function taille(n) {
    if (!entierPositif(n)) return "";
    if (n < 1024) return n + NBSP + "o";
    const unites = ["Kio", "Mio", "Gio"];
    let v = n / 1024, i = 0;
    while (v >= 1024 && i < unites.length - 1) {
      v /= 1024;
      i++;
    }
    return v.toFixed(1).replace(".", ",") + NBSP + unites[i];
  }

  /* ---- Catégories ---- */

  function libelleCategorie(nom) {
    if (nom === null || nom === undefined || nom === "" || nom === INCONNU.nom) return INCONNU.libelle;
    const c = etat.categories.find((x) => x.nom === nom);
    return c ? c.libelle : ligne(nom);
  }

  /* Classe de couleur d'une catégorie (style.css) : seulement pour un nom de la liste connue. */
  function classeCategorie(nom) {
    const connue = nom === INCONNU.nom || etat.categories.some((x) => x.nom === nom);
    return connue ? "categorie-" + String(nom).toLowerCase() : nom ? "categorie-autre" : "categorie-inconnu";
  }

  function puceCategorie(nom) {
    return el("span", "categorie " + classeCategorie(nom), libelleCategorie(nom));
  }

  /* ---- API ---- */

  class ErreurApi extends Error {
    constructor(genre, statut, message, champ) {
      super(message);
      this.genre = genre;          /* "reseau", "jeton", "http" ou "format" */
      this.statut = statut;
      this.champ = champ || null;  /* champ refusé (réponse 400 {"erreur","champ"}) */
    }
  }

  function messageStatut(statut) {
    if (statut === 404) return "Introuvable.";
    if (statut === 409) return "Conflit : cet élément existe déjà.";
    if (statut === 413) return "Requête trop grosse.";
    if (statut >= 500) return "Erreur interne du serveur.";
    return "Requête refusée (" + statut + ").";
  }

  async function api(methode, chemin, corps) {
    const entetes = { "X-SupMail-Jeton": etat.jeton, "Accept": "application/json" };
    const options = { method: methode, headers: entetes, credentials: "same-origin", cache: "no-store" };
    if (methode === "POST") {
      entetes["Content-Type"] = "application/json";
      options.body = JSON.stringify(corps === undefined ? {} : corps);
    }
    let reponse, brut;
    try {
      reponse = await fetch(chemin, options);
      brut = await reponse.text();
    } catch (e) {
      throw new ErreurApi("reseau", 0, MESSAGES.reseau);
    }
    let donnees = null;
    try {
      donnees = brut ? JSON.parse(brut) : null;
    } catch (e) {
      donnees = null;
    }
    if (reponse.status === 403) throw new ErreurApi("jeton", 403, MESSAGES.jeton);
    if (!reponse.ok) throw erreurHttp(reponse.status, donnees);
    if (!objet(donnees)) throw new ErreurApi("format", reponse.status, MESSAGES.format);
    return donnees;
  }

  function erreurHttp(statut, donnees) {
    const d = objet(donnees) ? donnees : {};
    const message = typeof d.erreur === "string" && d.erreur ? ligne(d.erreur) : messageStatut(statut);
    return new ErreurApi("http", statut, message, typeof d.champ === "string" ? d.champ : null);
  }

  /* Adresses : un identifiant n'y entre que s'il est un entier positif. */
  function adresseId(prefixe, id, suffixe) {
    if (!idValide(id)) throw new ErreurApi("format", 0, "Identifiant invalide.");
    return prefixe + id + (suffixe || "");
  }

  function adresseListe(statut, categorie, page) {
    const p = [];
    if (statut) p.push("statut=" + encodeURIComponent(statut));
    if (categorie) p.push("categorie=" + encodeURIComponent(categorie));
    p.push("page=" + (Number.isSafeInteger(page) && page > 0 ? page : 1));
    return "/api/emails?" + p.join("&");
  }

  /* ---- Annonces, bandeau ---- */

  function annoncer(message, erreur) {
    const zone = $("annonce");
    zone.textContent = message;
    zone.classList.toggle("erreur", !!erreur);
    if (etat.annonce !== null) clearTimeout(etat.annonce);
    etat.annonce = setTimeout(() => {
      zone.textContent = "";
      etat.annonce = null;
    }, ANNONCE_MS);
  }

  function arreterActualisation() {
    etat.arrete = true;
    if (etat.minuterie !== null) clearInterval(etat.minuterie);
    etat.minuterie = null;
  }

  /* Le bandeau est redessiné ou masqué : le focus qui y était (bouton Réessayer actionné au
   * clavier) passe au nouveau bouton, ou au titre de la vue. */
  function afficherBandeau(message, bouton, action) {
    const b = $("bandeau");
    const focusDedans = b.contains(document.activeElement);
    vider(b);
    b.appendChild(el("p", "bandeau-texte", message));
    const r = el("button", "bouton", bouton);
    r.type = "button";
    r.addEventListener("click", action);
    b.appendChild(r);
    b.hidden = false;
    if (focusDedans) r.focus();
  }

  function masquerBandeau() {
    if (etat.arrete) return;
    const b = $("bandeau");
    const focusDedans = b.contains(document.activeElement);
    b.hidden = true;
    vider(b);
    if (focusDedans) titreVue().focus();
  }

  /* Erreur de connexion (serveur arrêté, jeton refusé) : bandeau. Renvoie vrai si c'en était une. */
  function signalerConnexion(e) {
    if (!(e instanceof ErreurApi)) return false;
    if (e.genre === "jeton") {
      arreterActualisation();
      afficherBandeau(e.message, "Recharger la page", () => window.location.reload());
      $("maj").textContent = "Page expirée";
      return true;
    }
    if (e.genre === "reseau" && !etat.arrete) {
      afficherBandeau(e.message, "Réessayer", () => actualiser(false));
      $("maj").textContent = "Hors ligne";
      return true;
    }
    return false;
  }

  function messageErreur(e) {
    return e instanceof ErreurApi ? e.message : "Erreur inattendue.";
  }

  /* ---- Rendu commun ---- */

  function parcourir(racine, f) {
    for (let n = racine.firstChild; n; n = n.nextSibling) {
      if (n.nodeType !== 1) continue;
      if (f(n)) return n;
      const trouve = parcourir(n, f);
      if (trouve) return trouve;
    }
    return null;
  }

  function parCle(racine, cle) {
    return parcourir(racine, (n) => n.getAttribute("data-cle") === cle);
  }

  function premierFocalisable(racine) {
    return parcourir(racine, (n) => n.hasAttribute("data-cle") &&
      (n.tagName === "BUTTON" || n.tagName === "SELECT") && !n.disabled);
  }

  function cle(e, valeur) {
    e.setAttribute("data-cle", valeur);
    return e;
  }

  function etatVide(liste, message) {
    liste.appendChild(el("li", "vide", message));
  }

  function chargement(liste, lignes) {
    vider(liste);
    liste.setAttribute("aria-busy", "true");
    const li = el("li", "chargement");
    li.appendChild(el("span", "visuellement-cache", "Chargement…"));
    liste.appendChild(li);
    for (let i = 1; i < lignes; i++) {
      const s = el("li", "squelette");
      s.setAttribute("aria-hidden", "true");
      liste.appendChild(s);
    }
  }

  /*
   * Redessine une liste sans gêner l'utilisateur : rien ne change si les données sont les mêmes ;
   * sinon le focus revient sur le contrôle de même clé, ou sur la ligne qui a pris la place de la
   * sienne, ou sur le titre du bloc.
   */
  function redessiner(liste, nom, donnees, dessiner, titre) {
    const empreinte = JSON.stringify(donnees);
    if (etat.empreintes[nom] === empreinte && !liste.hasAttribute("aria-busy")) return;
    etat.empreintes[nom] = empreinte;
    const actif = document.activeElement;
    const dedans = actif && liste.contains(actif);
    const cleActive = dedans ? actif.getAttribute("data-cle") : null;
    let rang = -1;
    if (dedans) {
      let li = actif;
      while (li && li.parentNode !== liste) li = li.parentNode;
      rang = li ? Array.prototype.indexOf.call(liste.children, li) : -1;
    }
    vider(liste);
    liste.removeAttribute("aria-busy");
    dessiner(liste);
    if (!dedans) return;
    let cible = cleActive ? parCle(liste, cleActive) : null;
    if (!cible) {
      const lignes = liste.children;
      const n = lignes.length;
      const li = n > 0 && rang >= 0 ? lignes[Math.min(rang, n - 1)] : null;
      cible = li ? premierFocalisable(li) : null;
    }
    (cible || $(titre)).focus();
  }

  function nombre(id, n) {
    $(id).textContent = n > 0 ? String(n) : "";
  }

  /* ---- Nouveautés ---- */

  function copierCompteurs(c) {
    const r = {};
    if (!objet(c)) return r;
    for (const k of Object.keys(c)) if (entierPositif(c[k])) r[k] = c[k];
    return r;
  }

  function additionner(a, b) {
    const r = Object.assign({}, a);
    for (const k of Object.keys(b)) r[k] = (r[k] || 0) + b[k];
    return r;
  }

  /*
   * Compteurs à afficher. Tant que la visite n'est pas enregistrée : ceux du serveur, depuis la
   * visite précédente (ils deviennent les compteurs de départ). Une fois POST /api/visite fait, le
   * serveur compte depuis ce moment : on ajoute ces arrivées aux compteurs de départ, pour garder
   * « depuis votre dernière visite » tant que la page reste ouverte.
   */
  /* Même instant, quelle que soit l'écriture (fractions de seconde, « Z » ou « +01:00 ») : le
   * serveur peut relire la visite sous une autre forme que celle de sa réponse au POST. */
  function memeInstant(a, b) {
    if (a === b) return true;
    const x = lireDate(a), y = lireDate(b);
    return !!x && !!y && Math.abs(x.instant - y.instant) <= 1000;
  }

  function compteursAffiches(t) {
    const n = etat.nouveautes;
    const recus = copierCompteurs(t.nouveautes);
    const visite = typeof t.derniere_visite === "string" ? t.derniere_visite : null;
    if (n.maVisite === null) {
      n.visitePrecedente = visite;
      n.base = recus;
      return { compteurs: recus, depuis: visite };
    }
    if (visite !== null && memeInstant(visite, n.maVisite)) {
      return { compteurs: additionner(n.base, recus), depuis: n.visitePrecedente };
    }
    return { compteurs: recus, depuis: visite };          /* visite enregistrée par un autre onglet */
  }

  /*
   * Une correction de catégorie déplace l'e-mail d'un compteur à l'autre, sans attendre le
   * serveur : dans les compteurs de départ s'il est arrivé avant la visite enregistrée, sinon dans
   * les arrivées que le serveur a comptées (etat.tableau.nouveautes).
   */
  function deplacerCompteur(ancienne, nouvelle, dateIso) {
    const n = etat.nouveautes, t = etat.tableau;
    if (!t || ancienne === nouvelle || !etat.categories.some((x) => x.nom === nouvelle)) return;
    const d = lireDate(dateIso);
    const depuis = lireDate(n.visitePrecedente), visite = lireDate(n.maVisite);
    if (n.visitePrecedente !== null && (!d || !depuis || d.instant <= depuis.instant)) return;
    const recent = n.maVisite === null || (!!d && !!visite && d.instant > visite.instant);
    if (!recent && !n.base) return;
    if (recent && !objet(t.nouveautes)) t.nouveautes = {};
    const c = recent ? t.nouveautes : n.base;
    const a = ancienne || INCONNU.nom;
    if (!(entierPositif(c[a]) && c[a] > 0)) return;
    c[a]--;
    c[nouvelle] = (entierPositif(c[nouvelle]) ? c[nouvelle] : 0) + 1;
  }

  function dessinerNouveautes(t) {
    const { compteurs, depuis } = compteursAffiches(t);
    const noms = etat.categories.map((c) => c.nom).concat([INCONNU.nom]);
    for (const k of Object.keys(compteurs)) if (!noms.includes(k)) noms.push(k);
    let total = 0;
    for (const k of noms) total += compteurs[k] || 0;
    const d = lireDate(depuis);
    let note = d ? "Depuis votre dernière visite, " + dateLongue(d) : "Première visite : tous les e-mails reçus";
    note += total > 0 ? " · " + pluriel(total, "e-mail", "e-mails") : " · aucun nouvel e-mail";
    $("nouveautes-depuis").textContent = note;
    redessiner($("nouveautes-liste"), "nouveautes", { compteurs, noms }, (liste) => {
      for (const nom of noms) {
        const n = compteurs[nom] || 0;
        const li = cle(el("li", (n > 0 ? "compteur " : "compteur zero ") + classeCategorie(nom)), "n-" + nom);
        li.appendChild(el("span", "compteur-libelle", libelleCategorie(nom)));
        li.appendChild(el("span", "compteur-nombre", String(n)));
        liste.appendChild(li);
      }
    }, "titre-nouveautes");
  }

  /* ---- Contrôles d'action ---- */

  /*
   * Requête en cours : les contrôles de l'action sont marqués aria-disabled et ignorent clics et
   * choix, mais gardent le focus. Avec disabled, le navigateur retirerait le focus du contrôle
   * actionné pour le mettre sur <body> : l'utilisateur du clavier repartirait du haut de la page.
   * La valeur d'une liste est retenue pour être rétablie si elle change pendant la requête.
   */
  const valeursFigees = new WeakMap();

  function occuper(controles, oui) {
    for (const c of controles) {
      if (oui) {
        c.setAttribute("aria-disabled", "true");
        if (c.tagName === "SELECT") valeursFigees.set(c, c.value);
      } else {
        c.removeAttribute("aria-disabled");
      }
    }
  }

  function occupe(c) {
    return c.getAttribute("aria-disabled") === "true";
  }

  /*
   * Actions par objet (« email-5 », « evt-12 », « regle-3 ») : une seule requête à la fois par
   * objet. Ses contrôles portent data-entite ; ceux qu'un redessin crée pendant la requête naissent
   * occupés, et tous sont rendus à la réponse. Ainsi la réponse d'une ligne ne réactive jamais les
   * contrôles neufs d'une autre ligne dont la requête court encore (pas de double POST).
   */
  const entitesOccupees = new Set();

  function controleDe(c, entite) {
    c.setAttribute("data-entite", entite);
    if (entitesOccupees.has(entite)) occuper([c], true);
    return c;
  }

  function controlesDe(entite) {
    const l = [];
    parcourir(document.body, (n) => {
      if (n.getAttribute("data-entite") === entite) l.push(n);
      return false;
    });
    return l;
  }

  async function enAction(entite, f) {
    if (entitesOccupees.has(entite) || etat.arrete) return;
    entitesOccupees.add(entite);
    occuper(controlesDe(entite), true);
    etat.actions++;
    try {
      await f();
    } finally {
      entitesOccupees.delete(entite);
      occuper(controlesDe(entite), false);
      etat.actions--;
    }
  }

  /* Titre de la vue affichée : point de chute du focus quand son élément disparaît. */
  function titreVue() {
    return $("titre-" + etat.vue);
  }

  /*
   * Liste des catégories : ouvrir puis choisir envoie la correction (2 clics, sans confirmation).
   * Au clavier, les flèches changent la valeur d'une liste fermée sans l'ouvrir : le choix n'est
   * alors envoyé qu'avec Entrée (Échap ou la perte du focus l'annulent).
   */
  function listeCategories(email, idControle, cleControle, surChoix) {
    const select = cle(el("select", "choix-categorie"), cleControle);
    select.id = idControle;
    const vide = el("option", null, "Changer de catégorie…");
    vide.value = "";
    select.appendChild(vide);
    for (const c of etat.categories) {
      const o = el("option", null, c.nom === email.categorie ? c.libelle + " (actuelle)" : c.libelle);
      o.value = c.nom;
      if (c.nom === email.categorie) o.disabled = true;
      select.appendChild(o);
    }
    select.value = "";
    let clavier = false, enAttente = false;
    const NAVIGATION = ["ArrowUp", "ArrowDown", "ArrowLeft", "ArrowRight", "PageUp", "PageDown", "Home", "End"];
    function annuler() {
      enAttente = false;
      clavier = false;
      select.value = "";
      select.classList.remove("en-attente");
    }
    function valider() {
      const valeur = select.value;
      enAttente = false;
      clavier = false;
      select.classList.remove("en-attente");
      if (valeur) surChoix(valeur, select);
    }
    select.addEventListener("mousedown", (e) => {
      clavier = false;
      if (occupe(select)) e.preventDefault();          /* pas d'ouverture pendant la requête */
    });
    select.addEventListener("pointerdown", () => { clavier = false; });
    select.addEventListener("keydown", (e) => {
      const touche = typeof e.key === "string" ? e.key : "";
      const choix = !e.altKey && !e.ctrlKey && !e.metaKey &&
        (NAVIGATION.includes(touche) || (touche.length === 1 && touche !== " "));
      if (occupe(select)) {
        if (choix || touche === "Enter" || touche === " ") e.preventDefault();
        return;
      }
      if (touche === "Enter" && enAttente) {
        e.preventDefault();
        valider();
      } else if (touche === "Escape" && enAttente) {
        e.preventDefault();
        e.stopPropagation();
        annuler();
      } else if (choix) {
        clavier = true;
      }
    });
    select.addEventListener("change", () => {
      if (occupe(select)) {
        select.value = valeursFigees.has(select) ? valeursFigees.get(select) : "";
        return;
      }
      if (!select.value) return;
      if (clavier) {
        enAttente = true;
        select.classList.add("en-attente");
        annoncer("Entrée pour classer en " + libelleCategorie(select.value) + ", Échap pour annuler.");
        return;
      }
      valider();
    });
    select.addEventListener("blur", () => {
      if (enAttente) annuler();
      clavier = false;
    });
    return select;
  }

  function bouton(texteBouton, classe, cleBouton, action) {
    const b = cle(el("button", "bouton" + (classe ? " " + classe : ""), texteBouton), cleBouton);
    b.type = "button";
    b.addEventListener("click", () => {
      if (!occupe(b)) action();
    });
    return b;
  }

  /* Bouton Supprimer (événement, règle) : un premier clic l'arme, un second supprime. */
  function boutonSupprimer(nom, cleBouton, entite, surConfirme) {
    const b = controleDe(bouton("Supprimer", "discret", cleBouton, () => {
      if (!arme) {
        arme = true;
        b.textContent = "Confirmer la suppression";
        b.classList.add("arme");
        minuterie = setTimeout(desarmer, DESARMEMENT_MS);
        return;
      }
      desarmer();
      surConfirme();
    }), entite);
    let arme = false, minuterie = null;
    function desarmer() {
      arme = false;
      if (minuterie !== null) clearTimeout(minuterie);
      minuterie = null;
      b.textContent = "Supprimer";
      b.classList.remove("arme");
    }
    b.addEventListener("blur", () => { if (arme) desarmer(); });
    b.setAttribute("aria-label", "Supprimer " + nom);
    return b;
  }

  function boutonSupprimerEvenement(evt, cleBouton) {
    return boutonSupprimer("l'événement « " + (ligne(evt.titre) || "sans titre") + " »", cleBouton,
      "evt-" + evt.id, () => supprimerEvenement(evt));
  }

  /* ---- Actions ---- */

  function remplacer(liste, id, nouveau) {
    const r = [];
    for (const e of tableau(liste)) {
      if (!objet(e) || e.id !== id) r.push(e);
      else if (nouveau) r.push(nouveau);
    }
    return r;
  }

  /* Reporte l'e-mail renvoyé par le serveur dans les blocs et le panneau de détail. */
  function appliquerEmail(ancien, nouveau) {
    const t = etat.tableau;
    if (t) {
      const resteAVerifier = nouveau && nouveau.statut === "a_verifier" ? nouveau : null;
      t.a_verifier = remplacer(t.a_verifier, ancien.id, resteAVerifier);
      const enQuarantaine = tableau(t.quarantaine).find((e) => objet(e) && e.id === ancien.id);
      const resteEnQuarantaine = nouveau && nouveau.statut === "quarantaine"
        ? Object.assign({}, nouveau, { alertes: enQuarantaine ? enQuarantaine.alertes : [] }) : null;
      t.quarantaine = remplacer(t.quarantaine, ancien.id, resteEnQuarantaine);
      if (nouveau && nouveau.categorie !== ancien.categorie) {
        deplacerCompteur(ancien.categorie, nouveau.categorie, ancien.date);
      }
      dessinerTableau(t);
    }
    const d = etat.detail;
    if (d.donnees && objet(d.donnees.email) && d.donnees.email.id === ancien.id && nouveau) {
      d.donnees.email = nouveau;
      dessinerDetail(d.donnees);
    }
    if (etat.liste.chargee && nouveau) {
      const liste = $("emails-liste");
      const li = parCle(liste, "l-" + ancien.id);
      if (li) liste.replaceChild(ligneListe(nouveau), li);
    }
  }

  function intitule(email) {
    return ligne(email.objet) || "(sans objet)";
  }

  /* POST d'une action sur un e-mail ; ses contrôles sont occupés pendant la requête. Après la
   * réponse, les listes redessinées rendent le focus au contrôle de même clé ou à la ligne voisine. */
  function agir(email, action, corps, message) {
    if (!idValide(email.id)) return Promise.resolve();
    const entite = "email-" + email.id;
    return enAction(entite, async () => {
      try {
        const r = await api("POST", adresseId("/api/email/", email.id, "/" + action), corps);
        const nouveau = objet(r.email) && r.email.id === email.id ? r.email : null;
        appliquerEmail(email, nouveau);
        annoncer(message(nouveau || email));
      } catch (e) {
        for (const c of controlesDe(entite)) if (c.tagName === "SELECT") c.value = "";
        signalerConnexion(e);
        annoncer(messageErreur(e), true);
      }
    });
  }

  function changerCategorie(email, categorie) {
    return agir(email, "categorie", { categorie },
      (n) => "Classé en " + libelleCategorie(n.categorie || categorie) + " : " + intitule(email) + ".");
  }

  function confirmer(email) {
    return agir(email, "confirmer", {}, () => "Confirmé : " + intitule(email) + ".");
  }

  function ignorer(email) {
    return agir(email, "ignorer", {}, () => "Ignoré : " + intitule(email) + ".");
  }

  function supprimerEvenement(evt) {
    if (!idValide(evt.id)) return Promise.resolve();
    return enAction("evt-" + evt.id, async () => {
      try {
        await api("POST", adresseId("/api/evenement/", evt.id, "/supprimer"));
        appliquerEvenement(Object.assign({}, evt, { annule: true, retenu: false }));
        annoncer("Événement supprimé : " + (ligne(evt.titre) || "sans titre") + ".");
      } catch (e) {
        signalerConnexion(e);
        annoncer(messageErreur(e), true);
      }
    });
  }

  /* Reporte un événement modifié ou supprimé partout où il est affiché : À faire (un événement
   * annulé en sort), fiche de l'e-mail, calendrier. */
  function appliquerEvenement(evt) {
    const actif = evt.annule !== true;
    if (etat.tableau) {
      const t = etat.tableau;
      t.a_faire = tableau(t.a_faire).map((e) => (objet(e) && e.id === evt.id ? evt : e))
        .filter((e) => !objet(e) || e.id !== evt.id || actif);
      dessinerTableau(t);
    }
    const d = etat.detail.donnees;
    if (d) {
      d.evenements = tableau(d.evenements).map((e) => (objet(e) && e.id === evt.id ? evt : e));
      dessinerDetail(d);
    }
    appliquerEvenementCalendrier(evt);
  }

  /* ---- Lignes d'e-mail ---- */

  function raisonAlerte(a) {
    const regle = typeof a.regle === "string" ? a.regle : "";
    const detail = ligne(a.detail);
    const titre = Object.prototype.hasOwnProperty.call(REGLES, regle) ? REGLES[regle]
      : "Alerte « " + ligne(regle || "inconnue") + " »";
    if (!detail) return titre;
    if (detail.toLowerCase().startsWith(titre.toLowerCase())) return majuscule(detail);
    return titre + " : " + detail;
  }

  function listeRaisons(alertes) {
    const ul = el("ul", "raisons");
    for (const a of tableau(alertes)) {
      if (!objet(a)) continue;
      const g = Object.prototype.hasOwnProperty.call(GRAVITES, a.gravite) ? a.gravite : null;
      const li = el("li", "raison");
      li.appendChild(el("span", "gravite gravite-" + (g || "inconnue"), g ? GRAVITES[g] : "Inconnue"));
      li.appendChild(el("span", "raison-texte", raisonAlerte(a)));
      ul.appendChild(li);
    }
    return ul;
  }

  /* Confiance, étiquettes (5 au plus), justification : null quand le champ est absent. */
  function elementConfiance(email) {
    if (typeof email.confiance !== "number" || !(email.confiance >= 0 && email.confiance <= 1)) return null;
    return el("span", "confiance", "Confiance " + Math.round(email.confiance * 100) + NBSP + "%");
  }

  function listeEtiquettes(email) {
    const etiquettes = tableau(email.etiquettes).map(ligne).filter(Boolean).slice(0, 5);
    if (!etiquettes.length) return null;
    const ul = el("ul", "etiquettes");
    ul.setAttribute("aria-label", "Étiquettes");
    for (const e of etiquettes) ul.appendChild(el("li", null, e));
    return ul;
  }

  function elementJustification(email) {
    if (typeof email.justification !== "string" || !email.justification) return null;
    const j = el("p", "justification", ligne(email.justification));
    j.dir = "auto";
    return j;
  }

  function ajouter(parent, enfant) {
    if (enfant) parent.appendChild(enfant);
  }

  function metaCourriel(email) {
    const meta = el("div", "courriel-meta");
    meta.appendChild(puceCategorie(email.categorie));
    ajouter(meta, elementConfiance(email));
    if (Object.prototype.hasOwnProperty.call(SOURCES, email.source)) {
      meta.appendChild(el("span", "source", SOURCES[email.source]));
    }
    ajouter(meta, listeEtiquettes(email));
    if (email.ignore === true) meta.appendChild(el("span", "marque-ignore", "Ignoré"));
    return meta;
  }

  /* Ligne d'un bloc : prefixe « v » (à vérifier) ou « q » (quarantaine). */
  function ligneCourriel(email, prefixe) {
    const valide = idValide(email.id);
    const base = prefixe + "-" + (valide ? email.id : "x");
    const li = el("li", "courriel");
    if (valide) cle(li, base);
    const tete = el("div", "courriel-tete");
    const exp = el("span", "expediteur", ligne(email.expediteur) || "Expéditeur inconnu");
    exp.dir = "auto";
    tete.appendChild(exp);
    tete.appendChild(elementDate(email.date, "date", dateLigne));
    li.appendChild(tete);
    let titre;
    if (valide) {
      titre = cle(el("button", "lien-objet", intitule(email)), base + "-objet");
      titre.type = "button";
      titre.id = base + "-objet";
      titre.addEventListener("click", () => ouvrirDetail(email.id, titre));
    } else {
      titre = el("span", "lien-objet", intitule(email));
    }
    titre.dir = "auto";
    li.appendChild(titre);
    li.appendChild(metaCourriel(email));
    if (prefixe === "q") li.appendChild(listeRaisons(email.alertes));
    ajouter(li, elementJustification(email));
    if (prefixe === "v" && valide) li.appendChild(actionsCourriel(email, base, titre.id));
    return li;
  }

  function actionsCourriel(email, base, idTitre) {
    const groupe = el("div", "actions");
    groupe.setAttribute("role", "group");
    groupe.setAttribute("aria-labelledby", idTitre);
    const entite = "email-" + email.id;
    const ok = controleDe(bouton("Confirmer", "principal", base + "-confirmer", () => confirmer(email)), entite);
    ok.setAttribute("aria-describedby", idTitre);
    const idSelect = base + "-categorie";
    const etiquette = el("label", "visuellement-cache", "Changer la catégorie");
    etiquette.htmlFor = idSelect;
    const select = controleDe(listeCategories(email, idSelect, idSelect,
      (valeur) => changerCategorie(email, valeur)), entite);
    const non = controleDe(bouton("Ignorer", "discret", base + "-ignorer", () => ignorer(email)), entite);
    non.setAttribute("aria-describedby", idTitre);
    groupe.appendChild(ok);
    groupe.appendChild(etiquette);
    groupe.appendChild(select);
    groupe.appendChild(non);
    return groupe;
  }

  /* ---- À faire ---- */

  /* Ligne d'un événement (À faire, échéances du résumé) ; prefixe des clés, et bouton Supprimer. */
  function ligneEvenement(evt, prefixe, supprimable) {
    const valide = idValide(evt.id);
    const base = (prefixe || "e") + "-" + (valide ? evt.id : "x");
    const li = el("li", "evenement");
    if (valide) cle(li, base);
    const debut = lireDate(evt.debut);
    const quand = el("div", "evenement-quand");
    quand.appendChild(el("span", "evenement-jour", debut ? jourCourt(debut) : "Date inconnue"));
    if (debut) quand.appendChild(el("span", "evenement-heure", horaire(evt, debut)));
    li.appendChild(quand);
    const corps = el("div", "evenement-corps");
    const titreTexte = ligne(evt.titre) || "(sans titre)";
    let titre;
    if (idValide(evt.email_id)) {
      titre = cle(el("button", "lien-objet evenement-titre", titreTexte), base + "-titre");
      titre.type = "button";
      titre.title = "Ouvrir l'e-mail d'origine";
      titre.addEventListener("click", () => ouvrirDetail(evt.email_id, titre));
    } else {
      titre = el("span", "evenement-titre", titreTexte);
    }
    titre.dir = "auto";
    corps.appendChild(titre);
    corps.appendChild(metaEvenement(evt));
    li.appendChild(corps);
    if (valide && supprimable !== false) {
      const actions = el("div", "evenement-actions");
      actions.appendChild(boutonSupprimerEvenement(evt, base + "-supprimer"));
      li.appendChild(actions);
    }
    return li;
  }

  function metaEvenement(evt) {
    const meta = el("div", "evenement-meta");
    if (Object.prototype.hasOwnProperty.call(PRIORITES, evt.priorite)) {
      meta.appendChild(el("span", "priorite priorite-" + evt.priorite, PRIORITES[evt.priorite]));
    }
    if (Object.prototype.hasOwnProperty.call(TYPES_EVENEMENT, evt.type)) {
      meta.appendChild(el("span", "type-evenement", TYPES_EVENEMENT[evt.type]));
    }
    const lieu = ligne(evt.lieu);
    if (lieu) {
      const l = el("span", "lieu", lieu);
      l.dir = "auto";
      meta.appendChild(l);
    }
    return meta;
  }

  /* ---- Résumé du jour ---- */

  function dessinerResume(t) {
    const r = t.resume;
    $("bloc-resume").hidden = !objet(r);
    if (!objet(r)) return;
    const jour = typeof r.jour === "string" ? lireJourSaisi(r.jour) : null;
    const total = entierPositif(r.total) ? r.total : 0;
    $("resume-jour").textContent = (jour !== null ? majuscule(jourLong(dateDuJour(jour))) + " · " : "") +
      (total > 0 ? pluriel(total, "e-mail reçu", "e-mails reçus") : "aucun e-mail reçu");
    const recus = copierCompteurs(r.nouveautes);
    const noms = etat.categories.map((c) => c.nom).concat([INCONNU.nom]);
    for (const k of Object.keys(recus)) if (!noms.includes(k)) noms.push(k);
    const nonNuls = noms.filter((k) => recus[k] > 0);
    redessiner($("resume-compteurs"), "resume-compteurs", { recus, nonNuls, c: etat.categories }, (liste) => {
      if (!nonNuls.length) etatVide(liste, "Aucun e-mail reçu aujourd'hui.");
      for (const nom of nonNuls) {
        const li = cle(el("li", "compteur " + classeCategorie(nom)), "r-" + nom);
        li.appendChild(el("span", "compteur-libelle", libelleCategorie(nom)));
        li.appendChild(el("span", "compteur-nombre", String(recus[nom])));
        liste.appendChild(li);
      }
    }, "titre-resume");
    const echeances = tableau(r.echeances).filter(objet);
    $("resume-echeances-titre").textContent = echeances.length
      ? pluriel(echeances.length, "échéance", "échéances") + " à venir" : "Échéances à venir";
    redessiner($("resume-echeances"), "resume-echeances", echeances, (liste) => {
      if (!echeances.length) etatVide(liste, "Aucune échéance dans les prochains jours.");
      for (const e of echeances) liste.appendChild(ligneEvenement(e, "re", false));
    }, "titre-resume");
  }

  /* ---- Règles proposées (apprises des corrections) ---- */

  const CHAMPS_REGLE = { expediteur: "Expéditeur", domaine: "Domaine", mot_cle: "Mot-clé" };

  function libelleChampRegle(champ) {
    return Object.prototype.hasOwnProperty.call(CHAMPS_REGLE, champ) ? CHAMPS_REGLE[champ] : "Condition";
  }

  function dessinerPropositions(t) {
    const props = tableau(t.regles_proposees).filter((r) => objet(r) && idValide(r.id));
    redessiner($("propositions-liste"), "propositions", { props, c: etat.categories }, (liste) => {
      for (const r of props) liste.appendChild(ligneProposition(r));
    }, "titre-tableau");
    $("propositions").hidden = !props.length;               /* après le redessin, qui place le focus */
  }

  /* « Règle proposée : <valeur> → <catégorie> [Activer] [Refuser] ». */
  function ligneProposition(r) {
    const base = "p-" + r.id;
    const li = cle(el("li", "proposition"), base);
    const texte = el("div", "proposition-texte");
    const phrase = el("p", "proposition-phrase");
    phrase.id = base + "-phrase";
    phrase.appendChild(document.createTextNode("Règle proposée : "));
    const valeur = el("strong", "proposition-valeur", ligne(r.valeur) || "(vide)");
    valeur.dir = "auto";
    phrase.appendChild(valeur);
    phrase.appendChild(document.createTextNode(" → "));
    phrase.appendChild(puceCategorie(r.categorie));
    texte.appendChild(phrase);
    let note = libelleChampRegle(r.champ);
    if (entierPositif(r.corrections) && r.corrections > 0) {
      note += " · apprise de vos " + pluriel(r.corrections, "correction", "corrections");
    }
    texte.appendChild(el("p", "proposition-note", note));
    li.appendChild(texte);
    const actions = el("div", "actions proposition-actions");
    const entite = "regle-" + r.id;
    for (const [libelle, classe, action] of [["Activer", "principal", "activer"], ["Refuser", "discret", "refuser"]]) {
      const b = controleDe(bouton(libelle, classe, base + "-" + action, () => repondreProposition(r, action)), entite);
      b.setAttribute("aria-describedby", phrase.id);
      actions.appendChild(b);
    }
    li.appendChild(actions);
    return li;
  }

  function repondreProposition(r, action) {
    return enAction("regle-" + r.id, async () => {
      try {
        await api("POST", adresseId("/api/regle/", r.id, "/" + action));
        const t = etat.tableau;
        if (t) {
          t.regles_proposees = tableau(t.regles_proposees).filter((x) => !objet(x) || x.id !== r.id);
          dessinerPropositions(t);
        }
        etat.reglages.reglesAJour = false;            /* la liste des réglages est à relire */
        annoncer(action === "activer"
          ? "Règle activée : " + (ligne(r.valeur) || "(vide)") + " → " + libelleCategorie(r.categorie) + "."
          : "Règle refusée.");
      } catch (e) {
        signalerConnexion(e);
        annoncer(messageErreur(e), true);
      }
    });
  }

  /* ---- Tableau de bord ---- */

  function dessinerTableau(t) {
    dessinerPropositions(t);
    dessinerNouveautes(t);
    dessinerResume(t);
    const aFaire = tableau(t.a_faire).filter(objet);
    nombre("a-faire-nombre", aFaire.length);
    redessiner($("a-faire-liste"), "a_faire", aFaire, (liste) => {
      if (!aFaire.length) etatVide(liste, "Aucun examen ni devoir dans les 7 prochains jours.");
      for (const e of aFaire) liste.appendChild(ligneEvenement(e));
    }, "titre-a-faire");
    const aVerifier = tableau(t.a_verifier).filter(objet);
    nombre("a-verifier-nombre", aVerifier.length);
    redessiner($("a-verifier-liste"), "a_verifier", { l: aVerifier, c: etat.categories }, (liste) => {
      if (!aVerifier.length) etatVide(liste, "Rien à vérifier : tous les e-mails sont classés.");
      for (const e of aVerifier) liste.appendChild(ligneCourriel(e, "v"));
    }, "titre-a-verifier");
    const quarantaine = tableau(t.quarantaine).filter(objet);
    nombre("quarantaine-nombre", quarantaine.length);
    redessiner($("quarantaine-liste"), "quarantaine", quarantaine, (liste) => {
      if (!quarantaine.length) etatVide(liste, "Aucun e-mail en quarantaine.");
      for (const e of quarantaine) liste.appendChild(ligneCourriel(e, "q"));
    }, "titre-quarantaine");
  }

  function blocsIndisponibles() {
    for (const id of ["a-faire-liste", "a-verifier-liste", "quarantaine-liste"]) {
      const liste = $(id);
      if (!liste.hasAttribute("aria-busy")) continue;
      vider(liste);
      liste.removeAttribute("aria-busy");
      etatVide(liste, "Données indisponibles pour l'instant.");
    }
    const n = $("nouveautes-liste");
    if (n.hasAttribute("aria-busy")) {
      vider(n);
      n.removeAttribute("aria-busy");
    }
  }

  /* Un select a le focus (peut-être ouvert) ou une action est en cours : ne pas redessiner. */
  function interactionEnCours() {
    const actif = document.activeElement;
    return etat.actions > 0 || (!!actif && actif.tagName === "SELECT");
  }

  /*
   * La visite n'est enregistrée qu'une fois les compteurs réellement sous les yeux : tableau
   * chargé, vue « Tableau de bord » affichée, onglet visible. Sinon elle attend (changement de
   * vue, retour sur l'onglet, chargement suivant) ; un échec est retenté au chargement suivant.
   */
  async function enregistrerVisite() {
    if (etat.visite !== "a_faire" || etat.arrete || !etat.tableauCharge || etat.vue !== "tableau" ||
        document.hidden === true) return;
    etat.visite = "en_cours";
    try {
      const r = await api("POST", "/api/visite", {});
      const n = etat.nouveautes;
      n.maVisite = typeof r.derniere_visite === "string" ? r.derniere_visite : null;
      etat.visite = n.maVisite !== null ? "faite" : "a_faire";
      if (n.maVisite !== null && etat.tableau) {
        /* Ce que le serveur répondrait maintenant : rien de reçu depuis cette visite. */
        etat.tableau.derniere_visite = n.maVisite;
        etat.tableau.nouveautes = {};
      }
    } catch (e) {
      etat.visite = "a_faire";
      signalerConnexion(e);
    }
  }

  async function chargerTableau(auto) {
    if (etat.arrete || etat.chargement) return;
    if (auto && (interactionEnCours() || document.hidden === true)) return;
    etat.chargement = true;
    try {
      const t = await api("GET", "/api/tableau");
      if (auto && interactionEnCours()) return;          /* sera repris au prochain tour */
      masquerBandeau();
      etat.tableau = t;
      dessinerTableau(t);
      const n = maintenant();
      $("maj").textContent = "Actualisé à " + heure(n);
      etat.tableauCharge = true;
      await enregistrerVisite();                         /* après l'affichage des compteurs */
    } catch (e) {
      if (!signalerConnexion(e)) {
        afficherBandeau("Le tableau de bord n'a pas pu être chargé : " + messageErreur(e), "Réessayer",
          () => actualiser(false));
      }
      blocsIndisponibles();
    } finally {
      etat.chargement = false;
    }
  }

  async function chargerCategories() {
    try {
      const r = await api("GET", "/api/categories");
      const l = tableau(r.categories).filter((c) => objet(c) && typeof c.nom === "string" &&
        /^[A-Z_]{1,32}$/.test(c.nom) && c.nom !== INCONNU.nom && typeof c.libelle === "string")
        .map((c) => ({ nom: c.nom, libelle: ligne(c.libelle) || c.nom }));
      if (l.length) etat.categories = l;
    } catch (e) {
      /* Liste intégrée : la même que celle du serveur. */
    }
    remplirFiltreCategories();
    remplirCategoriesRegle();
    if (etat.reglages.reglesAJour) dessinerRegles();
  }

  function remplirFiltreCategories() {
    const select = $("filtre-categorie");
    const valeur = select.value;
    vider(select);
    const toutes = el("option", null, "Toutes");
    toutes.value = "";
    select.appendChild(toutes);
    for (const c of etat.categories) {
      const o = el("option", null, c.libelle);
      o.value = c.nom;
      select.appendChild(o);
    }
    select.value = etat.categories.some((c) => c.nom === valeur) ? valeur : "";
  }

  function actualiser(auto) {
    if (etat.vue === "emails" && !auto) chargerListe();
    if (etat.vue === "calendrier" && !auto && !etat.cal.edition) chargerCalendrier();
    if (etat.vue === "reglages" && !auto) chargerReglages();
    return chargerTableau(auto);
  }

  /* ---- Panneau de détail ---- */

  async function ouvrirDetail(id, origine) {
    if (!idValide(id)) return;
    const d = etat.detail;
    d.id = id;
    d.origine = origine || null;
    d.donnees = null;
    const numero = ++d.numero;
    const panneau = $("detail");
    const titre = $("detail-titre");
    const contenu = $("detail-contenu");
    titre.textContent = "Chargement…";
    vider(contenu);
    contenu.setAttribute("aria-busy", "true");
    panneau.hidden = false;
    titre.focus();
    try {
      const r = await api("GET", adresseId("/api/email/", id));
      if (numero !== d.numero || panneau.hidden) return;
      if (!objet(r.email) || r.email.id !== id) throw new ErreurApi("format", 200, MESSAGES.format);
      d.donnees = r;
      dessinerDetail(r);
    } catch (e) {
      if (numero !== d.numero || panneau.hidden) return;
      signalerConnexion(e);
      contenu.removeAttribute("aria-busy");
      titre.textContent = "E-mail indisponible";
      contenu.appendChild(el("p", "vide", messageErreur(e)));
    }
  }

  function fermerDetail() {
    const panneau = $("detail");
    if (panneau.hidden) return;
    panneau.hidden = true;
    const d = etat.detail;
    d.id = null;
    d.donnees = null;
    d.numero++;
    /* Retour à l'élément d'origine, ou à celui de même clé qui l'a remplacé (ligne redessinée
     * après une correction) ; sinon, ou s'il ne peut pas prendre le focus, au titre de la vue. */
    const o = d.origine;
    d.origine = null;
    const cleOrigine = o ? o.getAttribute("data-cle") : null;
    const cible = o && document.contains(o) ? o : cleOrigine ? parCle(document.body, cleOrigine) : null;
    if (cible) cible.focus();
    if (!cible || document.activeElement !== cible) titreVue().focus();
  }

  function champ(dl, nom, valeur) {
    dl.appendChild(el("dt", null, nom));
    const dd = el("dd");
    if (typeof valeur === "string") dd.textContent = valeur;
    else if (valeur) dd.appendChild(valeur);
    dl.appendChild(dd);
    return dd;
  }

  function section(contenu, titre) {
    const s = el("section", "detail-section");
    s.appendChild(el("h3", null, titre));
    contenu.appendChild(s);
    return s;
  }

  function dessinerDetail(r) {
    const email = r.email;
    const contenu = $("detail-contenu");
    const titre = $("detail-titre");
    const focusDedans = contenu.contains(document.activeElement)
      ? document.activeElement.getAttribute("data-cle") : null;
    vider(contenu);
    contenu.removeAttribute("aria-busy");
    titre.textContent = intitule(email);
    titre.dir = "auto";

    const dl = el("dl", "detail-champs");
    champ(dl, "De", ligne(email.expediteur) || "Expéditeur inconnu").dir = "auto";
    const d = lireDate(email.date);
    champ(dl, "Reçu", d ? majuscule(dateLongue(d)) : "Date inconnue");
    champ(dl, "Statut", Object.prototype.hasOwnProperty.call(STATUTS, email.statut) ? STATUTS[email.statut] : "Inconnu");
    champ(dl, "Classement", metaCourriel(email));
    if (typeof email.justification === "string" && email.justification) {
      champ(dl, "Justification", ligne(email.justification)).dir = "auto";
    }
    contenu.appendChild(dl);

    if (idValide(email.id)) {
      const actions = el("div", "actions detail-actions");
      const entite = "email-" + email.id;
      const etiquette = el("label", "etiquette-champ", "Catégorie");
      etiquette.htmlFor = "d-categorie";
      actions.appendChild(etiquette);
      actions.appendChild(controleDe(listeCategories(email, "d-categorie", "d-categorie",
        (valeur) => changerCategorie(email, valeur)), entite));
      if (email.statut === "a_verifier") {
        actions.appendChild(controleDe(bouton("Confirmer", "principal", "d-confirmer", () => confirmer(email)), entite));
        actions.appendChild(controleDe(bouton("Ignorer", "discret", "d-ignorer", () => ignorer(email)), entite));
      }
      contenu.appendChild(actions);
    }

    const s = section(contenu, "Extrait");
    const extrait = el("p", "extrait", texte(r.extrait).trim() || "Aucun texte.");
    extrait.dir = "auto";
    s.appendChild(extrait);
    s.appendChild(el("p", "note", "Texte nettoyé et masqué : le HTML d'origine, les liens et les images ne sont jamais affichés."));

    const pieces = tableau(r.pieces).filter(objet);
    if (pieces.length) {
      const ul = el("ul", "pieces");
      for (const p of pieces) {
        const li = el("li", "piece");
        const nom = el("span", "piece-nom", ligne(p.nom) || "(sans nom)");
        nom.dir = "auto";
        li.appendChild(nom);
        const infos = [taille(p.taille), p.type_reel ? "type réel : " + ligne(p.type_reel) : ""].filter(Boolean);
        if (infos.length) li.appendChild(el("span", "piece-infos", infos.join(" · ")));
        const v = Object.prototype.hasOwnProperty.call(VERDICTS, p.verdict) ? p.verdict : null;
        li.appendChild(el("span", "verdict verdict-" + (v || "inconnu"), v ? VERDICTS[v] : "Verdict inconnu"));
        if (p.raison) li.appendChild(el("span", "piece-raison", ligne(p.raison)));
        ul.appendChild(li);
      }
      section(contenu, "Pièces jointes").appendChild(ul);
    }

    const alertes = tableau(r.alertes).filter(objet);
    if (alertes.length) section(contenu, "Alertes de sécurité").appendChild(listeRaisons(alertes));

    const evenements = tableau(r.evenements).filter(objet);
    if (evenements.length) {
      const ul = el("ul", "liste detail-evenements");
      for (const evt of evenements) {
        const li = el("li", "evenement");
        const debut = lireDate(evt.debut);
        const quand = el("div", "evenement-quand");
        quand.appendChild(el("span", "evenement-jour", debut ? jourCourt(debut) : "Date inconnue"));
        if (debut) quand.appendChild(el("span", "evenement-heure", horaire(evt, debut)));
        li.appendChild(quand);
        const corps = el("div", "evenement-corps");
        const t = el("span", "evenement-titre", ligne(evt.titre) || "(sans titre)");
        t.dir = "auto";
        corps.appendChild(t);
        corps.appendChild(metaEvenement(evt));
        li.appendChild(corps);
        const actions = el("div", "evenement-actions");
        if (evt.retenu === true) {
          actions.appendChild(el("span", "marque-ignore", "Retenu : e-mail à vérifier"));
        } else if (evt.annule === true) {
          actions.appendChild(el("span", "marque-ignore", "Supprimé"));
        }
        if (idValide(evt.id) && (evt.annule !== true || evt.retenu === true)) {
          actions.appendChild(boutonSupprimerEvenement(evt, "d-evt-" + evt.id + "-supprimer"));
        }
        li.appendChild(actions);
        ul.appendChild(li);
      }
      section(contenu, "Événements détectés").appendChild(ul);
    }

    if (focusDedans) {
      const cible = parCle(contenu, focusDedans);
      if (cible && !cible.disabled) cible.focus();
      else titre.focus();
    }
  }

  /* ---- Liste complète ---- */

  function ligneListe(email) {
    const valide = idValide(email.id);
    const li = el("li", "courriel courriel-compact");
    if (valide) cle(li, "l-" + email.id);
    li.appendChild(elementDate(email.date, "date", dateLigne));
    const exp = el("span", "expediteur", ligne(email.expediteur) || "Expéditeur inconnu");
    exp.dir = "auto";
    li.appendChild(exp);
    let titre;
    if (valide) {
      titre = cle(el("button", "lien-objet", intitule(email)), "l-" + email.id + "-objet");
      titre.type = "button";
      titre.addEventListener("click", () => ouvrirDetail(email.id, titre));
    } else {
      titre = el("span", "lien-objet", intitule(email));
    }
    titre.dir = "auto";
    li.appendChild(titre);
    const fin = el("span", "courriel-etat");
    fin.appendChild(puceCategorie(email.categorie));
    const s = Object.prototype.hasOwnProperty.call(STATUTS, email.statut) ? email.statut : null;
    fin.appendChild(el("span", "statut statut-" + (s || "inconnu"), s ? STATUTS[s] : "Inconnu"));
    if (email.ignore === true) fin.appendChild(el("span", "marque-ignore", "Ignoré"));
    li.appendChild(fin);
    /* Sous l'objet : confiance, étiquettes et justification, comme dans les blocs. */
    const complement = el("div", "courriel-complement");
    ajouter(complement, elementConfiance(email));
    ajouter(complement, listeEtiquettes(email));
    ajouter(complement, elementJustification(email));
    if (complement.firstChild) li.appendChild(complement);
    return li;
  }

  /*
   * Charge une page de la liste (par défaut la page courante, qui ne change qu'une fois la réponse
   * reçue : après un échec, Suivante redemande la même page). Pendant le chargement, les boutons
   * de page sont occupés, pas désactivés : celui qu'on vient d'actionner garde le focus.
   */
  async function chargerListe(page) {
    const l = etat.liste;
    const numero = ++l.numero;
    const voulue = Number.isSafeInteger(page) && page > 0 ? page : l.page;
    const liste = $("emails-liste");
    chargement(liste, 4);
    $("page-etat").textContent = "";
    occuper([$("page-precedente"), $("page-suivante")], true);
    try {
      const r = await api("GET", adresseListe(l.statut, l.categorie, voulue));
      if (numero !== l.numero) return;
      masquerBandeau();
      l.chargee = true;
      const emails = tableau(r.emails).filter(objet);
      l.pages = Number.isSafeInteger(r.pages) && r.pages > 0 ? r.pages : 1;
      l.page = Math.min(Number.isSafeInteger(r.page) && r.page > 0 ? r.page : voulue, l.pages);
      const total = entierPositif(r.total) ? r.total : emails.length;
      vider(liste);
      liste.removeAttribute("aria-busy");
      if (!emails.length) etatVide(liste, "Aucun e-mail ne correspond à ces filtres.");
      for (const e of emails) liste.appendChild(ligneListe(e));
      $("emails-resume").textContent = total > 0 ? pluriel(total, "e-mail", "e-mails") : "";
      $("page-etat").textContent = "Page " + l.page + " sur " + l.pages;
      finirPagination(liste);
    } catch (e) {
      if (numero !== l.numero) return;
      signalerConnexion(e);
      vider(liste);
      liste.removeAttribute("aria-busy");
      etatVide(liste, "La liste n'a pas pu être chargée : " + messageErreur(e));
      $("emails-resume").textContent = "";
      finirPagination(liste);
    }
  }

  /* Boutons de page après un chargement. Celui qui a le focus et ne sert plus (première ou
   * dernière page atteinte) le cède d'abord à la première ligne : désactivé, il le perdrait. */
  function finirPagination(liste, l = etat.liste, ids = ["page-precedente", "page-suivante"]) {
    const boutons = [[$(ids[0]), l.page <= 1], [$(ids[1]), l.page >= l.pages]];
    occuper(boutons.map((b) => b[0]), false);
    const actif = document.activeElement;
    if (boutons.some(([b, inutile]) => inutile && b === actif)) {
      (premierFocalisable(liste) || titreVue()).focus();
    }
    for (const [b, inutile] of boutons) b.disabled = inutile;
  }

  function changerFiltre() {
    const l = etat.liste;
    l.statut = $("filtre-statut").value;
    l.categorie = $("filtre-categorie").value;
    l.page = 1;
    chargerListe();
  }

  function changerPage(ecart, bouton) {
    if (occupe(bouton)) return;                       /* chargement en cours */
    const l = etat.liste;
    const page = l.page + ecart;
    if (page < 1 || page > l.pages) return;
    chargerListe(page);
  }

  /* ---- Formulaires ---- */

  /* Caractères de contrôle (C0, DEL, C1) : le serveur les refuse dans tout texte saisi. */
  const CONTROLES = /[\u0000-\u001F\u007F-\u009F]/;

  function longueur(s) {
    return Array.from(s).length;                      /* points de code, comme le serveur */
  }

  function erreurTexte(v, nom, obligatoire, max) {
    if (obligatoire && !v.trim()) return nom + " est vide.";
    if (longueur(v) > max) return nom + " : " + max + " caractères au plus.";
    if (CONTROLES.test(v)) return nom + " : caractère de contrôle refusé.";
    return null;
  }

  /* Champ étiqueté, avec sa zone d'erreur (citée par aria-describedby). */
  function champSaisie(parent, id, libelle, type, valeur) {
    const d = el("div", "champ");
    const l = el("label", null, libelle);
    l.htmlFor = id;
    d.appendChild(l);
    const i = el("input");
    i.id = id;
    i.type = type;
    i.value = valeur;
    i.setAttribute("aria-describedby", id + "-erreur");
    d.appendChild(i);
    const e = el("p", "erreur-champ");
    e.id = id + "-erreur";
    d.appendChild(e);
    parent.appendChild(d);
    return i;
  }

  function caseACocher(parent, id, libelle, coche) {
    const d = el("div", "champ-case");
    const i = el("input");
    i.id = id;
    i.type = "checkbox";
    i.checked = coche;
    i.setAttribute("aria-describedby", id + "-erreur");
    d.appendChild(i);
    const l = el("label", null, libelle);
    l.htmlFor = id;
    d.appendChild(l);
    const e = el("p", "erreur-champ");
    e.id = id + "-erreur";
    d.appendChild(e);
    parent.appendChild(d);
    return i;
  }

  /* Erreurs { id du champ: message } : texte à côté du champ et aria-invalid ; les autres champs
   * de la liste sont remis à zéro. */
  function marquerErreurs(ids, erreurs) {
    for (const id of ids) {
      const champ = $(id), zone = $(id + "-erreur");
      if (!champ || !zone) continue;
      const m = Object.prototype.hasOwnProperty.call(erreurs, id) ? erreurs[id] : "";
      zone.textContent = m;
      if (m) champ.setAttribute("aria-invalid", "true");
      else champ.removeAttribute("aria-invalid");
    }
  }

  /* « AAAA-MM-JJ » (champ date) → jour depuis 1970, ou null si la date n'existe pas. */
  function lireJourSaisi(v) {
    const m = /^(\d{4})-(\d{2})-(\d{2})$/.exec(v);
    if (!m) return null;
    const a = Number(m[1]), mo = Number(m[2]), j = Number(m[3]);
    if (a < 1970 || mo < 1 || mo > 12 || j < 1 || j > new Date(Date.UTC(a, mo, 0)).getUTCDate()) return null;
    return Math.floor(Date.UTC(a, mo - 1, j) / JOUR_MS);
  }

  /* « HH:MM » (champ heure, secondes tolérées) → minutes depuis minuit, ou null. */
  function lireHeureSaisie(v) {
    const m = /^(\d{2}):(\d{2})(?::\d{2}(?:\.\d{1,3})?)?$/.exec(v);
    if (!m || Number(m[1]) > 23 || Number(m[2]) > 59) return null;
    return Number(m[1]) * 60 + Number(m[2]);
  }

  /* ---- Calendrier ---- */

  /* Jour depuis 1970 (à Tunis) → { jour, a, mo, j, semaine }. */
  function dateDuJour(n) {
    const d = new Date(n * JOUR_MS);
    return { jour: n, a: d.getUTCFullYear(), mo: d.getUTCMonth() + 1, j: d.getUTCDate(), semaine: d.getUTCDay() };
  }

  function jourIso(n) {
    const d = dateDuJour(n);
    return String(d.a).padStart(4, "0") + "-" + deux(d.mo) + "-" + deux(d.j);
  }

  /* Instant → « 2026-12-11T08:30:00+01:00 » (heure de Tunis). */
  function isoTunis(instant) {
    const d = aTunis(instant);
    return jourIso(d.jour) + "T" + heure(d) + ":00+01:00";
  }

  function lundi(n) {
    return n - ((dateDuJour(n).semaine + 6) % 7);
  }

  function premierDuMois(a, mo) {
    return Math.floor(Date.UTC(a, mo - 1, 1) / JOUR_MS);    /* Date.UTC ramène mo = 0 ou 13 */
  }

  /* « vendredi 4 décembre » (avec l'année si ce n'est pas l'année en cours). */
  function jourLong(d) {
    return JOURS_LONGS[d.semaine] + " " + d.j + " " + MOIS_LONGS[d.mo - 1] + (d.a !== maintenant().a ? " " + d.a : "");
  }

  /* Période affichée : jours [debut, fin) ; le mois commence un lundi et finit un dimanche. */
  function periodeCalendrier() {
    const c = etat.cal;
    if (c.mode === "semaine") {
      const debut = lundi(c.jour);
      return { mode: "semaine", debut, fin: debut + 7 };
    }
    const d = dateDuJour(c.jour);
    const premier = premierDuMois(d.a, d.mo), suivant = premierDuMois(d.a, d.mo + 1);
    return { mode: "mois", debut: lundi(premier), fin: lundi(suivant - 1) + 7, mois: d.mo, annee: d.a };
  }

  function libellePeriode(p) {
    if (p.mode === "mois") return majuscule(MOIS_LONGS[p.mois - 1]) + " " + p.annee;
    const a = dateDuJour(p.debut), b = dateDuJour(p.fin - 1);
    return "Semaine du " + a.j + " " + MOIS[a.mo - 1] + (a.a !== b.a ? " " + a.a : "") + " au " + b.j + " " +
      MOIS[b.mo - 1] + " " + b.a;
  }

  /* Jours couverts : du début au jour de la fin (exclue) ; null si la date de début est illisible. */
  function joursCouverts(evt) {
    const d = lireDate(evt.debut);
    if (!d) return null;
    const f = lireDate(evt.fin);
    return { premier: d.jour, dernier: f && f.instant > d.instant ? aTunis(f.instant - 1).jour : d.jour };
  }

  function typeEvenement(evt) {
    return Object.prototype.hasOwnProperty.call(TYPES_EVENEMENT, evt.type) ? evt.type : "autre";
  }

  /* "retenu" (e-mail à vérifier), "annule" ou null (actif). */
  function etatEvenement(evt) {
    return evt.retenu === true ? "retenu" : evt.annule === true ? "annule" : null;
  }

  const ETATS_EVENEMENT = { retenu: "Retenu", annule: "Annulé" };

  function modifiable(evt) {
    return idValide(evt.id) && (evt.annule !== true || evt.retenu === true);
  }

  /* Journée entière d'abord, puis par heure de début, puis par titre. */
  function ordreEvenements(a, b) {
    const ja = a.journee === true ? 0 : 1, jb = b.journee === true ? 0 : 1;
    if (ja !== jb) return ja - jb;
    const da = lireDate(a.debut), db = lireDate(b.debut);
    const ecart = (da ? da.instant : 0) - (db ? db.instant : 0);
    return ecart || ligne(a.titre).localeCompare(ligne(b.titre), "fr");
  }

  /* Morceau de texte d'une puce, séparé du précédent par une espace (lecture d'écran). */
  function partie(parent, classe, contenu) {
    if (parent.firstChild) parent.appendChild(document.createTextNode(" "));
    const s = el("span", classe, contenu);
    parent.appendChild(s);
    return s;
  }

  /* Puce d'un événement, un jour donné : type en toutes lettres (la couleur n'est jamais le seul
   * repère), heure, état, titre ; et l'horaire complet et le lieu en vue « semaine ». */
  function puceEvenement(evt, n, detaillee) {
    const type = typeEvenement(evt), e = etatEvenement(evt);
    const b = cle(el("button", "evt evt-" + type + (e ? " evt-" + e : "")),
      "c-" + (idValide(evt.id) ? evt.id : "x") + "-" + jourIso(n));
    b.type = "button";
    partie(b, "evt-type", TYPES_EVENEMENT[type]);
    const debut = lireDate(evt.debut);
    const h = !debut ? "" : evt.journee === true ? (detaillee ? "Toute la journée" : "")
      : detaillee ? horaire(evt, debut) : heure(debut);
    if (h) partie(b, "evt-heure", h);
    if (e) partie(b, "evt-etat", ETATS_EVENEMENT[e]);
    partie(b, "evt-titre", ligne(evt.titre) || "(sans titre)").dir = "auto";
    const lieu = ligne(evt.lieu);
    if (detaillee && lieu) partie(b, "evt-lieu", lieu).dir = "auto";
    b.addEventListener("click", () => ouvrirFiche(evt, b.getAttribute("data-cle")));
    return b;
  }

  function listePuces(evts, n, detaillee) {
    const ul = el("ul", "cal-evts");
    for (const evt of evts) {
      const li = el("li");
      li.appendChild(puceEvenement(evt, n, detaillee));
      ul.appendChild(li);
    }
    return ul;
  }

  const JOURS_SEMAINE = [1, 2, 3, 4, 5, 6, 0];       /* du lundi au dimanche */

  function grilleMois(p, parJour) {
    const auj = maintenant().jour;
    const table = el("table", "cal-mois");
    table.appendChild(el("caption", "visuellement-cache", libellePeriode(p)));
    const tete = el("thead"), rangee = el("tr");
    for (const s of JOURS_SEMAINE) {
      const th = el("th");
      th.setAttribute("scope", "col");
      const court = el("span", null, JOURS[s]);
      court.setAttribute("aria-hidden", "true");
      th.appendChild(court);
      th.appendChild(el("span", "visuellement-cache", JOURS_LONGS[s]));
      rangee.appendChild(th);
    }
    tete.appendChild(rangee);
    table.appendChild(tete);
    const corps = el("tbody");
    for (let n = p.debut; n < p.fin; n += 7) {
      const semaine = el("tr");
      for (let k = n; k < n + 7; k++) {
        const d = dateDuJour(k), evts = parJour.get(k) || [];
        const td = cle(el("td", "cal-jour" + (d.mo !== p.mois ? " hors-mois" : "") + (evts.length ? "" : " cal-vide")),
          "j-" + jourIso(k));
        if (k === auj) {
          td.classList.add("aujourdhui");
          td.setAttribute("aria-current", "date");
        }
        const entete = el("div", "cal-jour-tete");
        const num = el("span", "cal-num", String(d.j));
        num.setAttribute("aria-hidden", "true");
        entete.appendChild(num);
        entete.appendChild(el("span", "cal-date", majuscule(jourLong(d))));
        td.appendChild(entete);
        if (evts.length) td.appendChild(listePuces(evts, k, false));
        semaine.appendChild(td);
      }
      corps.appendChild(semaine);
    }
    table.appendChild(corps);
    return table;
  }

  /* Semaine : grille de 07:00 à 20:00 par quarts d'heure, 52 rangées ; les classes gl-N (début à la
   * rangée N) et gh-N (sur N rangées) de style.css placent heures, groupes et événements. */
  const GRILLE_DEBUT = 7 * 60, GRILLE_FIN = 20 * 60, QUART = 15;
  const QUARTS = (GRILLE_FIN - GRILLE_DEBUT) / QUART;
  const DUREE_SANS_FIN = 60;                         /* minutes, quand la fin manque ou précède le début */

  function rangeesCss(a, b) {
    return "gl-" + (a + 1) + " gh-" + (b - a);
  }

  /* Quarts [a, b) d'un événement à l'heure le jour n : coupé à 07:00 et à 20:00 (hors de la plage, il
   * va au bord ; son heure reste écrite dans le bouton), deux quarts au moins pour rester lisible. */
  function rangees(evt, n) {
    const d = lireDate(evt.debut), f = lireDate(evt.fin);
    const fin = f && f.instant > d.instant ? f.instant : d.instant + DUREE_SANS_FIN * 60000;
    const minuit = n * JOUR_MS - DECALAGE_TUNIS_MS;
    const quart = (instant, arrondi) =>
      arrondi((Math.min(Math.max((instant - minuit) / 60000, GRILLE_DEBUT), GRILLE_FIN) - GRILLE_DEBUT) / QUART);
    const a = Math.min(quart(d.instant, Math.floor), QUARTS - 2);
    return { evt, a, b: Math.max(quart(fin, Math.ceil), a + 2) };
  }

  /* Événements à l'heure d'un jour, déjà dans l'ordre des débuts : ceux qui se chevauchent forment un
   * groupe, où la grille CSS (placement dense) les met côte à côte ; un événement seul garde toute
   * la largeur. L'ordre du document reste celui des heures (tabulation, lecture d'écran). */
  function plageHoraire(evts, n) {
    const plage = el(evts.length ? "ul" : "div", "cal-plage");
    const groupes = [];
    for (const evt of evts) {
      const r = rangees(evt, n), g = groupes[groupes.length - 1];
      if (g && r.a < g.b) {
        g.b = Math.max(g.b, r.b);
        g.evts.push(r);
      } else {
        groupes.push({ a: r.a, b: r.b, evts: [r] });
      }
    }
    for (const g of groupes) {
      const li = el("li", "cal-groupe " + rangeesCss(g.a, g.b));
      for (const r of g.evts) {
        const b = puceEvenement(r.evt, n, true);
        b.className += " " + rangeesCss(r.a - g.a, r.b - g.a);
        li.appendChild(b);
      }
      plage.appendChild(li);
    }
    return plage;
  }

  function colonneHeures() {
    const c = el("div", "cal-heures");
    c.setAttribute("aria-hidden", "true");                 /* l'heure est écrite dans chaque bouton */
    for (let m = GRILLE_DEBUT; m < GRILLE_FIN; m += 60) {
      c.appendChild(el("span", "cal-heure " + rangeesCss((m - GRILLE_DEBUT) / QUART, (m + 60 - GRILLE_DEBUT) / QUART),
        deux(m / 60) + ":00"));
    }
    return c;
  }

  /* Chaque jour : titre, bandeau « journée entière », plage horaire ; sous 48rem, style.css en fait
   * une liste. */
  function grilleSemaine(p, parJour) {
    const auj = maintenant().jour;
    const g = el("div", "cal-semaine");
    g.appendChild(colonneHeures());
    for (let n = p.debut; n < p.fin; n++) {
      const d = dateDuJour(n), evts = parJour.get(n) || [];
      const s = cle(el("section", "cal-jour" + (n === auj ? " aujourdhui" : "")), "j-" + jourIso(n));
      const titre = el("h3", "cal-jour-titre", JOURS[d.semaine] + " " + d.j + " " + MOIS[d.mo - 1]);
      titre.id = "cal-j-" + jourIso(n);
      s.setAttribute("aria-labelledby", titre.id);
      if (n === auj) s.setAttribute("aria-current", "date");
      s.appendChild(titre);
      const journee = evts.filter((e) => e.journee === true);
      if (journee.length) {
        const ul = listePuces(journee, n, true);
        ul.classList.add("cal-journee");
        s.appendChild(ul);
      }
      if (!evts.length) s.appendChild(el("p", "cal-rien", "Rien de prévu"));
      s.appendChild(plageHoraire(evts.filter((e) => e.journee !== true), n));
      g.appendChild(s);
    }
    return g;
  }

  function dessinerCalendrier() {
    const c = etat.cal, p = c.periode;
    if (!p) return;
    const parJour = new Map();
    let nombre = 0;
    for (const evt of c.evenements) {
      const j = joursCouverts(evt);
      if (!j) continue;
      const premier = Math.max(j.premier, p.debut), dernier = Math.min(j.dernier, p.fin - 1);
      if (premier <= dernier) nombre++;
      for (let n = premier; n <= dernier; n++) {
        if (!parJour.has(n)) parJour.set(n, []);
        parJour.get(n).push(evt);
      }
    }
    for (const l of parJour.values()) l.sort(ordreEvenements);
    redessiner($("cal-grille"), "calendrier", { p, e: c.evenements }, (g) => {
      if (!nombre) {
        g.appendChild(el("p", "cal-note", p.mode === "mois" ? "Aucun événement ce mois-ci." : "Aucun événement cette semaine."));
      }
      g.appendChild(p.mode === "mois" ? grilleMois(p, parJour) : grilleSemaine(p, parJour));
    }, "titre-calendrier");
  }

  /* En-tête : libellé de la période, mode choisi, intitulés de Précédent et Suivant. */
  function dessinerPeriode() {
    const c = etat.cal;
    if (c.jour === null) c.jour = maintenant().jour;
    const p = periodeCalendrier();
    $("cal-periode").textContent = libellePeriode(p);
    $("cal-mois").setAttribute("aria-pressed", String(c.mode === "mois"));
    $("cal-semaine").setAttribute("aria-pressed", String(c.mode === "semaine"));
    $("cal-precedent").setAttribute("aria-label", c.mode === "mois" ? "Mois précédent" : "Semaine précédente");
    $("cal-suivant").setAttribute("aria-label", c.mode === "mois" ? "Mois suivant" : "Semaine suivante");
    return p;
  }

  /* Charge la période affichée (si la vue est à l'écran) ; une réponse périmée est ignorée. */
  async function chargerCalendrier() {
    const c = etat.cal;
    const p = dessinerPeriode();
    if (etat.vue !== "calendrier") {
      c.chargee = false;
      return;
    }
    const numero = ++c.numero;
    const grille = $("cal-grille");
    grille.setAttribute("aria-busy", "true");
    if (!grille.firstChild) grille.appendChild(el("p", "vide", "Chargement…"));
    try {
      const r = await api("GET", "/api/evenements?debut=" + jourIso(p.debut) + "&fin=" + jourIso(p.fin));
      if (numero !== c.numero) return;
      masquerBandeau();
      c.chargee = true;
      c.periode = p;
      c.evenements = tableau(r.evenements).filter(objet);
      dessinerCalendrier();
      if (c.fiche && !c.edition) {
        const frais = c.evenements.find((e) => idValide(e.id) && e.id === c.fiche.id);
        if (frais) {
          c.fiche = frais;
          dessinerFiche();
        }
      }
    } catch (e) {
      if (numero !== c.numero) return;
      signalerConnexion(e);
      delete etat.empreintes.calendrier;
      vider(grille);
      grille.removeAttribute("aria-busy");
      grille.appendChild(el("p", "vide", "Le calendrier n'a pas pu être chargé : " + messageErreur(e)));
    }
  }

  function changerModeCalendrier(mode) {
    if (etat.cal.mode === mode) return;
    etat.cal.mode = mode;
    chargerCalendrier();
  }

  function deplacerCalendrier(sens) {
    const c = etat.cal;
    if (c.jour === null) c.jour = maintenant().jour;
    if (c.mode === "semaine") {
      c.jour += 7 * sens;
    } else {
      const d = dateDuJour(c.jour);
      c.jour = premierDuMois(d.a, d.mo + sens);
    }
    chargerCalendrier();
  }

  function calendrierAujourdhui() {
    etat.cal.jour = maintenant().jour;
    chargerCalendrier();
  }

  /* Un événement modifié ou supprimé ailleurs (À faire, détail, fiche) : calendrier et fiche. */
  function appliquerEvenementCalendrier(evt) {
    const c = etat.cal;
    if (c.fiche && idValide(evt.id) && c.fiche.id === evt.id) {
      c.fiche = evt;
      if (!modifiable(evt)) c.edition = false;
      if (!c.edition) dessinerFiche();
    }
    if (!c.chargee) return;
    c.evenements = c.evenements.map((e) => (e.id === evt.id ? evt : e));
    dessinerCalendrier();
  }

  /* ---- Fiche d'un événement (à côté du calendrier) ---- */

  function ouvrirFiche(evt, origine) {
    const c = etat.cal;
    c.fiche = evt;
    c.origine = origine || null;
    c.edition = false;
    dessinerFiche();
    $("cal-fiche-titre").focus();
  }

  function fermerFiche() {
    const c = etat.cal;
    c.fiche = null;
    c.edition = false;
    $("cal-fiche").hidden = true;
    $("vue-calendrier").classList.remove("fiche-ouverte");
    const cible = c.origine ? parCle($("cal-grille"), c.origine) : null;
    c.origine = null;
    (cible || $("titre-calendrier")).focus();
  }

  function focusFiche(cleControle) {
    (parCle($("cal-fiche-contenu"), cleControle) || $("cal-fiche-titre")).focus();
  }

  /* « Vendredi 4 décembre, 09:00 – 11:00 », « Du … au …, toute la journée ». */
  function quandLong(evt) {
    const d = lireDate(evt.debut);
    if (!d) return "Date inconnue";
    if (evt.journee !== true) return majuscule(jourLong(d)) + ", " + horaire(evt, d);
    const f = lireDate(evt.fin);
    const dernier = f && f.instant > d.instant ? aTunis(f.instant - 1) : d;
    if (dernier.jour > d.jour) return "Du " + jourLong(d) + " au " + jourLong(dernier) + ", toute la journée";
    return majuscule(jourLong(d)) + ", toute la journée";
  }

  function dessinerFiche() {
    const c = etat.cal, evt = c.fiche;
    const section = $("cal-fiche"), titre = $("cal-fiche-titre"), contenu = $("cal-fiche-contenu");
    if (!evt) {
      section.hidden = true;
      return;
    }
    const actif = document.activeElement;
    const cleFocus = actif && contenu.contains(actif) ? actif.getAttribute("data-cle") || "" : null;
    vider(contenu);
    section.hidden = false;
    $("vue-calendrier").classList.add("fiche-ouverte");
    titre.textContent = ligne(evt.titre) || "(sans titre)";
    titre.dir = "auto";
    const type = typeEvenement(evt), e = etatEvenement(evt);
    const tete = el("p", "cal-fiche-type");
    tete.appendChild(el("span", "evt-pastille evt-" + type, TYPES_EVENEMENT[type]));
    if (e) tete.appendChild(el("span", "marque-ignore", e === "retenu" ? "Retenu : e-mail à vérifier" : "Annulé"));
    contenu.appendChild(tete);
    const dl = el("dl", "detail-champs");
    champ(dl, "Quand", quandLong(evt));
    const lieu = ligne(evt.lieu);
    if (lieu) champ(dl, "Lieu", lieu).dir = "auto";
    if (Object.prototype.hasOwnProperty.call(PRIORITES, evt.priorite)) {
      champ(dl, "Priorité", el("span", "priorite priorite-" + evt.priorite, PRIORITES[evt.priorite]));
    }
    if (Object.prototype.hasOwnProperty.call(SOURCES_EVENEMENT, evt.source)) {
      champ(dl, "Source", SOURCES_EVENEMENT[evt.source]);
    }
    contenu.appendChild(dl);
    const actions = el("div", "actions cal-fiche-actions");
    if (idValide(evt.email_id)) {
      const lien = bouton("Ouvrir l'e-mail d'origine", "", "f-email", () => ouvrirDetail(evt.email_id, lien));
      actions.appendChild(lien);
    }
    if (modifiable(evt)) {
      if (!c.edition) {
        actions.appendChild(controleDe(bouton("Modifier", "", "f-modifier", ouvrirEdition), "evt-" + evt.id));
      }
      actions.appendChild(boutonSupprimerEvenement(evt, "f-supprimer"));
    }
    if (actions.firstChild) contenu.appendChild(actions);
    if (c.edition && modifiable(evt)) contenu.appendChild(formulaireEvenement(evt));
    if (cleFocus !== null) focusFiche(cleFocus);
  }

  function ouvrirEdition() {
    etat.cal.edition = true;
    dessinerFiche();
    $("f-titre").focus();
  }

  function fermerEdition() {
    etat.cal.edition = false;
    dessinerFiche();
    focusFiche("f-modifier");
  }

  /* Valeurs du formulaire tirées de l'événement. La fin est exclue : pour une journée entière,
   * « Fin » montre le dernier jour ; vide quand l'événement tient en un jour. */
  function valeursFiche(evt) {
    const d = lireDate(evt.debut), f = lireDate(evt.fin);
    const journee = evt.journee === true;
    const v = { titre: ligne(evt.titre), lieu: ligne(evt.lieu), journee, date: d ? jourIso(d.jour) : "",
      heure: d && !journee ? heure(d) : "", dateFin: "", heureFin: "" };
    if (d && f && f.instant > d.instant) {
      if (journee) {
        const dernier = aTunis(f.instant - 1);
        if (dernier.jour > d.jour) v.dateFin = jourIso(dernier.jour);
      } else {
        if (f.jour !== d.jour) v.dateFin = jourIso(f.jour);
        v.heureFin = heure(f);
      }
    }
    return v;
  }

  const CHAMPS_EVENEMENT = ["f-titre", "f-date", "f-heure", "f-date-fin", "f-heure-fin", "f-journee", "f-lieu"];

  function formulaireEvenement(evt) {
    const v = valeursFiche(evt);
    const f = el("form", "formulaire cal-formulaire");
    f.id = "f-formulaire";
    f.setAttribute("novalidate", "");
    f.setAttribute("aria-label", "Modifier l'événement");
    champSaisie(f, "f-titre", "Titre", "text", v.titre).setAttribute("maxlength", String(TEXTE_MAX));
    const debut = el("div", "rangee");
    champSaisie(debut, "f-date", "Date", "date", v.date);
    const heures = [champSaisie(debut, "f-heure", "Heure", "time", v.heure).parentNode];
    f.appendChild(debut);
    const fin = el("div", "rangee");
    champSaisie(fin, "f-date-fin", "Dernier jour (facultatif)", "date", v.dateFin);
    heures.push(champSaisie(fin, "f-heure-fin", "Heure de fin (facultative)", "time", v.heureFin).parentNode);
    f.appendChild(fin);
    const journee = caseACocher(f, "f-journee", "Toute la journée", v.journee);
    const montrerHeures = () => { for (const h of heures) h.hidden = journee.checked; };
    journee.addEventListener("change", montrerHeures);
    montrerHeures();
    champSaisie(f, "f-lieu", "Lieu (facultatif)", "text", v.lieu).setAttribute("maxlength", String(TEXTE_MAX));
    const erreur = el("p", "erreur-formulaire");
    erreur.id = "f-erreur";
    f.appendChild(erreur);
    const actions = el("div", "actions");
    const entite = "evt-" + evt.id;
    const ok = controleDe(cle(el("button", "bouton principal", "Enregistrer"), "f-enregistrer"), entite);
    ok.id = "f-enregistrer";
    ok.type = "submit";
    actions.appendChild(ok);
    actions.appendChild(controleDe(bouton("Annuler", "discret", "f-annuler", fermerEdition), entite));
    f.appendChild(actions);
    f.addEventListener("submit", (e) => {
      e.preventDefault();
      if (!occupe(ok)) enregistrerFiche(evt, v);
    });
    return f;
  }

  /* Contrôles du serveur (contrat de la phase 5), refaits avant l'envoi ; seuls les champs
   * changés partent (début, fin et journée ensemble). Renvoie { erreurs, corps }. */
  function verifierFiche(avant) {
    const erreurs = {}, corps = {};
    const journee = $("f-journee").checked;
    const s = { titre: $("f-titre").value, lieu: $("f-lieu").value, date: $("f-date").value.trim(),
      heure: journee ? "" : $("f-heure").value.trim(), dateFin: $("f-date-fin").value.trim(),
      heureFin: journee ? "" : $("f-heure-fin").value.trim() };
    /* Titre et lieu contrôlés seulement s'ils changent : une invitation .ics peut en apporter de
     * plus longs, qu'on garde en ne changeant que la date. */
    if (s.titre.trim() !== avant.titre.trim()) {
      const t = erreurTexte(s.titre, "Le titre", true, TEXTE_MAX);
      if (t) erreurs["f-titre"] = t;
      else corps.titre = s.titre.trim();
    }
    if (s.lieu.trim() !== avant.lieu.trim()) {
      const l = erreurTexte(s.lieu, "Le lieu", false, TEXTE_MAX);
      if (l) erreurs["f-lieu"] = l;
      else corps.lieu = s.lieu.trim() || null;
    }
    const change = s.date !== avant.date || journee !== avant.journee || s.dateFin !== avant.dateFin ||
      (!journee && (s.heure !== avant.heure || s.heureFin !== avant.heureFin));
    if (!change) return { erreurs, corps };
    const jd = lireJourSaisi(s.date);
    if (jd === null) erreurs["f-date"] = s.date ? "Date invalide." : "Date manquante.";
    const md = journee ? 0 : lireHeureSaisie(s.heure);
    if (md === null) erreurs["f-heure"] = s.heure ? "Heure invalide." : "Heure manquante.";
    const jf = s.dateFin ? lireJourSaisi(s.dateFin) : null;
    if (s.dateFin && jf === null) erreurs["f-date-fin"] = "Date invalide.";
    const mf = s.heureFin ? lireHeureSaisie(s.heureFin) : null;
    if (s.heureFin && mf === null) erreurs["f-heure-fin"] = "Heure invalide.";
    else if (!journee && s.dateFin && !s.heureFin) erreurs["f-heure-fin"] = "Heure de fin manquante.";
    if (Object.keys(erreurs).length) return { erreurs, corps };
    const debut = jd * JOUR_MS + md * 60000 - DECALAGE_TUNIS_MS;
    let fin = null;
    const champFin = jf !== null && jf < jd ? "f-date-fin" : journee ? "f-date-fin" : "f-heure-fin";
    if (journee && jf !== null && jf !== jd) fin = (jf + 1) * JOUR_MS - DECALAGE_TUNIS_MS;
    if (!journee && mf !== null) fin = (jf !== null ? jf : jd) * JOUR_MS + mf * 60000 - DECALAGE_TUNIS_MS;
    if (Math.abs(debut - Date.now()) > AN_MS) erreurs["f-date"] = "La date doit être à moins d'un an d'aujourd'hui.";
    else if (fin !== null && fin <= debut) erreurs[champFin] = "La fin doit être après le début.";
    else if (fin !== null && Math.abs(fin - Date.now()) > AN_MS) {
      erreurs[champFin] = "La fin doit être à moins d'un an d'aujourd'hui.";
    } else {
      Object.assign(corps, { debut: isoTunis(debut), fin: fin === null ? null : isoTunis(fin), journee });
    }
    return { erreurs, corps };
  }

  const CHAMPS_SERVEUR_EVENEMENT = { titre: "f-titre", debut: "f-date", journee: "f-journee", lieu: "f-lieu" };

  /* Champ du formulaire désigné par le serveur (400 {"erreur","champ"}), ou null. */
  function champEvenement(champServeur) {
    if (champServeur === "fin") return $("f-journee").checked ? "f-date-fin" : "f-heure-fin";
    return Object.prototype.hasOwnProperty.call(CHAMPS_SERVEUR_EVENEMENT, champServeur)
      ? CHAMPS_SERVEUR_EVENEMENT[champServeur] : null;
  }

  function enregistrerFiche(evt, avant) {
    const { erreurs, corps } = verifierFiche(avant);
    marquerErreurs(CHAMPS_EVENEMENT, erreurs);
    $("f-erreur").textContent = "";
    const premier = CHAMPS_EVENEMENT.find((id) => erreurs[id]);
    if (premier) {
      $(premier).focus();
      return;
    }
    if (!Object.keys(corps).length) {
      fermerEdition();
      annoncer("Aucune modification.");
      return;
    }
    /* La fiche a pu être fermée, ou celle d'un autre événement ouverte, pendant la requête. */
    const memeFiche = () => !!etat.cal.fiche && etat.cal.fiche.id === evt.id;
    enAction("evt-" + evt.id, async () => {
      try {
        const r = await api("POST", adresseId("/api/evenement/", evt.id), corps);
        if (!objet(r.evenement) || r.evenement.id !== evt.id) throw new ErreurApi("format", 200, MESSAGES.format);
        if (memeFiche()) etat.cal.edition = false;
        appliquerEvenement(r.evenement);
        if (memeFiche()) focusFiche("f-modifier");
        annoncer("Événement modifié : " + (ligne(r.evenement.titre) || "sans titre") + ".");
      } catch (e) {
        signalerConnexion(e);
        annoncer(messageErreur(e), true);
        if (!memeFiche() || !etat.cal.edition || !$("f-formulaire")) return;
        const id = e instanceof ErreurApi && e.genre === "http" ? champEvenement(e.champ) : null;
        marquerErreurs(CHAMPS_EVENEMENT, id ? { [id]: e.message } : {});
        $("f-erreur").textContent = id ? "" : messageErreur(e);
        if (id) $(id).focus();
      }
    });
  }

  /* « Exporter (.ics) » : GET /api/calendrier.ics avec le jeton (un lien simple ne peut pas le
   * porter), puis téléchargement du Blob reçu sous le nom supmail.ics. */
  async function exporterCalendrier() {
    const b = $("cal-exporter");
    if (occupe(b) || etat.arrete) return;
    occuper([b], true);
    try {
      let reponse;
      try {
        reponse = await fetch("/api/calendrier.ics", { method: "GET", credentials: "same-origin", cache: "no-store",
          headers: { "X-SupMail-Jeton": etat.jeton, "Accept": "text/calendar" } });
      } catch (e) {
        throw new ErreurApi("reseau", 0, MESSAGES.reseau);
      }
      if (reponse.status === 403) throw new ErreurApi("jeton", 403, MESSAGES.jeton);
      if (!reponse.ok) {
        let donnees = null;
        try {
          donnees = JSON.parse(await reponse.text());
        } catch (e) {
          donnees = null;
        }
        throw erreurHttp(reponse.status, donnees);
      }
      const fichier = await reponse.blob();
      const lien = document.createElement("a");
      lien.href = URL.createObjectURL(fichier);
      lien.download = "supmail.ics";
      lien.hidden = true;
      document.body.appendChild(lien);
      lien.click();
      lien.remove();
      const adresse = lien.getAttribute("href");
      setTimeout(() => URL.revokeObjectURL(adresse), REVOCATION_MS);
      annoncer("Calendrier exporté : supmail.ics, à importer dans l'agenda du téléphone.");
    } catch (e) {
      signalerConnexion(e);
      annoncer(messageErreur(e), true);
    } finally {
      occuper([b], false);
    }
  }

  /* ---- Réglages ---- */

  /* Champs du formulaire : chemins (absolus, 260 caractères au plus), IA, seuils de sécurité
   * (entiers dans les limites que donne le serveur). */
  const REGLAGES = [
    { cle: "dossier_depot", groupe: "reglages-fichiers", type: "chemin", libelle: "Dossier de dépôt des e-mails",
      aide: "Chemin absolu du dossier où Outlook enregistre les e-mails (.eml)." },
    { cle: "modele_gguf", groupe: "reglages-fichiers", type: "chemin", libelle: "Modèle d'IA local (.gguf)",
      aide: "Chemin absolu du fichier .gguf ; vide : pas de modèle local." },
    { cle: "ia_active", groupe: "reglages-ia", type: "case",
      libelle: "Classer avec l'IA les e-mails que les règles ne savent pas classer" },
    { cle: "taille_email_max_mo", groupe: "reglages-seuils", type: "nombre", libelle: "Taille d'un e-mail (Mo)" },
    { cle: "taille_pj_max_mo", groupe: "reglages-seuils", type: "nombre", libelle: "Taille d'une pièce jointe (Mo)" },
    { cle: "nb_pj_max", groupe: "reglages-seuils", type: "nombre", libelle: "Pièces jointes par e-mail" },
    { cle: "ratio_max", groupe: "reglages-seuils", type: "nombre", libelle: "Taux de compression d'une archive" },
    { cle: "debit_max", groupe: "reglages-seuils", type: "nombre", libelle: "E-mails par minute" },
  ];
  const IDS_REGLAGES = REGLAGES.map((d) => "r-" + d.cle);
  const CHEMIN_MAX = 260;
  const CHEMIN_ABSOLU = /^([A-Za-z]:[\\/]|[\\/])/;

  function construireReglages() {
    for (const d of REGLAGES) {
      const id = "r-" + d.cle;
      const bloc = el("div", d.type === "case" ? "champ-case" : "champ");
      const etiquette = el("label", null, d.libelle);
      etiquette.htmlFor = id;
      const i = el("input");
      i.id = id;
      if (d.type === "case") {
        i.type = "checkbox";
        bloc.appendChild(i);
        bloc.appendChild(etiquette);
      } else {
        i.type = d.type === "nombre" ? "number" : "text";
        if (d.type === "nombre") {
          i.setAttribute("step", "1");
          i.setAttribute("inputmode", "numeric");
        } else {
          i.setAttribute("spellcheck", "false");
          i.setAttribute("autocomplete", "off");
          i.classList.add("champ-chemin");
        }
        bloc.appendChild(etiquette);
        bloc.appendChild(i);
      }
      const aide = el("p", "aide-champ", d.aide || "");
      aide.id = id + "-aide";
      const note = el("p", "note-champ");
      note.id = id + "-note";
      note.hidden = true;
      const erreur = el("p", "erreur-champ");
      erreur.id = id + "-erreur";
      for (const p of [aide, note, erreur]) bloc.appendChild(p);
      i.setAttribute("aria-describedby", aide.id + " " + note.id + " " + erreur.id);
      $(d.groupe).appendChild(bloc);
    }
  }

  function limite(cle) {
    const l = etat.reglages.limites[cle];
    return objet(l) && Number.isSafeInteger(l.min) && Number.isSafeInteger(l.max) && l.min <= l.max ? l : null;
  }

  /* Valeurs et limites renvoyées par le serveur, notes « prochain démarrage » : redemarrage_requis
   * nomme, pour GET, les réglages lus au démarrage seulement ; pour POST, ceux de ces réglages que
   * cet envoi a changés, marqués « Modifié » jusqu'au rechargement de la page. */
  function appliquerReglages(r, limites, redemarrage, envoi) {
    const g = etat.reglages;
    const cles = tableau(redemarrage).filter((x) => typeof x === "string");
    if (envoi) for (const k of cles) g.modifies.add(k);
    else g.auDemarrage = cles;
    if (objet(limites)) g.limites = limites;
    const v = {};
    for (const d of REGLAGES) {
      const x = r[d.cle];
      if (d.type === "case") v[d.cle] = x === true;
      else if (d.type === "nombre") v[d.cle] = Number.isSafeInteger(x) ? String(x) : "";
      else v[d.cle] = typeof x === "string" ? ligne(x) : "";
    }
    g.valeurs = v;
    for (const d of REGLAGES) {
      const i = $("r-" + d.cle);
      if (d.type === "case") i.checked = v[d.cle];
      else i.value = v[d.cle];
      const note = $("r-" + d.cle + "-note"), modifie = g.modifies.has(d.cle);
      note.hidden = !modifie && !g.auDemarrage.includes(d.cle);
      note.textContent = modifie ? "Modifié : prendra effet au prochain démarrage de SupMail."
        : "Lu au démarrage de SupMail : un changement prendra effet au prochain démarrage.";
      const l = d.type === "nombre" ? limite(d.cle) : null;
      if (l) {
        i.setAttribute("min", String(l.min));
        i.setAttribute("max", String(l.max));
        $("r-" + d.cle + "-aide").textContent = "Nombre entier, entre " + l.min + " et " + l.max + ".";
      }
    }
  }

  function chargerReglages() {
    etat.reglages.chargee = true;
    chargerValeursReglages();
    chargerRegles();
    chargerAlertes(1);
  }

  async function chargerValeursReglages() {
    const g = etat.reglages;
    const numero = ++g.numero;
    try {
      const r = await api("GET", "/api/reglages");
      if (numero !== g.numero) return;
      if (!objet(r.reglages)) throw new ErreurApi("format", 200, MESSAGES.format);
      masquerBandeau();
      marquerErreurs(IDS_REGLAGES, {});
      $("reglages-erreur").textContent = "";
      appliquerReglages(r.reglages, r.limites, r.redemarrage_requis);
    } catch (e) {
      if (numero !== g.numero) return;
      signalerConnexion(e);
      $("reglages-erreur").textContent = "Les réglages n'ont pas pu être chargés : " + messageErreur(e);
    }
  }

  function erreurChemin(v) {
    if (!v) return null;
    const t = erreurTexte(v, "Le chemin", false, CHEMIN_MAX);
    if (t) return t;
    return CHEMIN_ABSOLU.test(v) ? null : "Le chemin doit être absolu (par exemple C:\\SupMail\\depot).";
  }

  /* Contrôles du serveur refaits avant l'envoi ; seuls les réglages changés partent. */
  function verifierReglages() {
    const g = etat.reglages, erreurs = {}, corps = {};
    for (const d of REGLAGES) {
      const id = "r-" + d.cle, i = $(id);
      if (d.type === "case") {
        if (i.checked !== g.valeurs[d.cle]) corps[d.cle] = i.checked;
        continue;
      }
      const v = i.value.trim();
      if (d.type === "chemin") {
        const m = erreurChemin(v);
        if (m) erreurs[id] = m;
        else if (v !== g.valeurs[d.cle]) corps[d.cle] = v || null;
        continue;
      }
      const l = limite(d.cle);
      const n = /^\d{1,9}$/.test(v) ? Number(v) : NaN;
      if (!Number.isSafeInteger(n) || (l ? n < l.min || n > l.max : n < 1)) {
        erreurs[id] = l ? "Nombre entier attendu, entre " + l.min + " et " + l.max + "." : "Nombre entier attendu.";
      } else if (String(n) !== g.valeurs[d.cle]) {
        corps[d.cle] = n;
      }
    }
    return { erreurs, corps };
  }

  function enregistrerReglages() {
    const g = etat.reglages, zone = $("reglages-erreur");
    if (entitesOccupees.has("reglages")) return;
    if (!g.valeurs) {
      zone.textContent = "Réglages indisponibles : actualisez pour les relire avant de les modifier.";
      return;
    }
    const { erreurs, corps } = verifierReglages();
    marquerErreurs(IDS_REGLAGES, erreurs);
    zone.textContent = "";
    const premier = IDS_REGLAGES.find((id) => erreurs[id]);
    if (premier) {
      $(premier).focus();
      return;
    }
    if (!Object.keys(corps).length) {
      annoncer("Aucun changement à enregistrer.");
      return;
    }
    enAction("reglages", async () => {
      try {
        const r = await api("POST", "/api/reglages", corps);
        if (!objet(r.reglages)) throw new ErreurApi("format", 200, MESSAGES.format);
        appliquerReglages(r.reglages, null, r.redemarrage_requis, true);
        annoncer("Réglages enregistrés.");
      } catch (e) {
        signalerConnexion(e);
        annoncer(messageErreur(e), true);
        const id = e instanceof ErreurApi && e.genre === "http" && IDS_REGLAGES.includes("r-" + e.champ)
          ? "r-" + e.champ : null;
        marquerErreurs(IDS_REGLAGES, id ? { [id]: e.message } : {});
        zone.textContent = id ? "" : messageErreur(e);
        if (id) $(id).focus();
      }
    });
  }

  /* ---- Règles de classement ---- */

  const ORIGINES_REGLE = { defaut: "Par défaut", manuelle: "Manuelle", apprise: "Apprise" };

  /* Catégories qu'une règle peut donner : toutes sauf SUSPECT (seule la sécurité le décide) ; un
   * domaine peut n'en donner aucune (AUCUNE, envoyée null : le domaine de l'école). */
  const AUCUNE = "aucune";

  function optionsCategorieRegle(select, champ, avecChoisir) {
    const options = avecChoisir ? [["", "Choisir…"]] : [];
    if (champ === "domaine") options.push([AUCUNE, "Aucune (domaine de l'école)"]);
    for (const c of etat.categories) if (c.nom !== "SUSPECT") options.push([c.nom, c.libelle]);
    for (const [valeur, libelle] of options) {
      const o = el("option", null, libelle);
      o.value = valeur;
      select.appendChild(o);
    }
  }

  /* Option de la catégorie enregistrée d'une règle, "" si elle n'est pas proposée. */
  function optionCategorieRegle(r) {
    if (r.categorie === null && r.champ === "domaine") return AUCUNE;
    return r.categorie !== "SUSPECT" && etat.categories.some((c) => c.nom === r.categorie) ? r.categorie : "";
  }

  function libelleCategorieRegle(c) {
    return c === null ? "Aucune" : libelleCategorie(c);
  }

  function remplirCategoriesRegle() {
    const select = $("nr-categorie");
    const valeur = select.value;
    vider(select);
    optionsCategorieRegle(select, $("nr-champ").value, true);
    select.value = Array.from(select.options).some((o) => o.value === valeur) ? valeur : "";
  }

  /* Valeur d'une règle, contrôlée comme le serveur : adresse (partie locale de 1 à 64 caractères
   * ASCII visibles sans « "(),:;<>[\] », 254 en tout), domaine (étiquettes de 1 à 63 caractères
   * [a-z0-9-] sans tiret au bord, 253 en tout), mot-clé de 2 à 64 caractères. */
  const ETIQUETTE = "[a-z0-9]([a-z0-9-]{0,61}[a-z0-9])?";
  const DOMAINE_REGLE = new RegExp("^(?=.{1,253}$)" + ETIQUETTE + "(\\." + ETIQUETTE + ")+$", "i");
  const LOCALE_REGLE = /^[!#-'*+\-./0-9=?A-Z^-~]{1,64}$/;

  function erreurValeurRegle(champ, v) {
    if (champ === "expediteur") {
      const i = v.indexOf("@");
      return i > 0 && v.length <= 254 && LOCALE_REGLE.test(v.slice(0, i)) && DOMAINE_REGLE.test(v.slice(i + 1)) ? null
        : "Une adresse e-mail est attendue (par exemple scolarite@supcom.tn).";
    }
    if (champ === "domaine") {
      return DOMAINE_REGLE.test(v) ? null : "Un nom de domaine est attendu (par exemple supcom.tn).";
    }
    const n = longueur(v);
    return n < 2 || n > 64 || CONTROLES.test(v)
      ? "La valeur doit faire de 2 à 64 caractères, sans caractère de contrôle." : null;
  }

  async function chargerRegles() {
    const g = etat.reglages;
    const numero = ++g.numeroRegles;
    const corps = $("regles-liste");
    corps.setAttribute("aria-busy", "true");
    try {
      const r = await api("GET", "/api/regles");
      if (numero !== g.numeroRegles) return;
      masquerBandeau();
      g.regles = tableau(r.regles).filter(objet);
      g.reglesAJour = true;
      dessinerRegles();
    } catch (e) {
      if (numero !== g.numeroRegles) return;
      signalerConnexion(e);
      delete etat.empreintes.regles;
      vider(corps);
      corps.removeAttribute("aria-busy");
      corps.appendChild(ligneMessage("Les règles n'ont pas pu être chargées : " + messageErreur(e)));
    }
  }

  function ligneMessage(message) {
    const tr = el("tr");
    const td = el("td", "vide", message);
    td.setAttribute("colspan", "7");
    tr.appendChild(td);
    return tr;
  }

  function dessinerRegles() {
    const g = etat.reglages;
    redessiner($("regles-liste"), "regles", { l: g.regles, e: g.edition, c: etat.categories }, (corps) => {
      if (!g.regles.length) corps.appendChild(ligneMessage("Aucune règle."));
      for (const r of g.regles) corps.appendChild(ligneRegle(r));
    }, "titre-regles");
  }

  function cellule(tr, classe, contenu, entete) {
    const td = el("td", classe);
    if (entete) td.setAttribute("data-entete", entete);
    if (typeof contenu === "string") td.textContent = contenu;
    else if (contenu) td.appendChild(contenu);
    tr.appendChild(td);
    return td;
  }

  function ligneRegle(r) {
    const valide = idValide(r.id);
    const base = "g-" + (valide ? r.id : "x");
    const entite = "regle-" + r.id;
    const edition = valide && etat.reglages.edition === r.id;
    const tr = el("tr", edition ? "en-edition" : null);
    if (valide) cle(tr, base);
    const valeur = ligne(r.valeur) || "(vide)";
    cellule(tr, "regle-champ", libelleChampRegle(r.champ), "Condition");
    if (edition) {
      const td = cellule(tr, "regle-valeur", null, "Valeur");
      const l = el("label", "visuellement-cache", "Valeur de la règle");
      l.htmlFor = base + "-valeur";
      td.appendChild(l);
      /* Saisie gardée : une autre règle peut faire redessiner le tableau pendant la modification. */
      const g = etat.reglages, brouillon = g.brouillon && g.brouillon.id === r.id ? g.brouillon : null;
      const v = controleDe(cle(el("input"), base + "-valeur"), entite);
      v.id = base + "-valeur";
      v.type = "text";
      v.value = brouillon ? brouillon.valeur : ligne(r.valeur);
      v.setAttribute("aria-describedby", base + "-erreur");
      v.setAttribute("spellcheck", "false");
      v.addEventListener("keydown", (e) => {
        if (e.key === "Enter") {
          e.preventDefault();
          enregistrerRegle(r);
        } else if (e.key === "Escape") {
          e.preventDefault();
          fermerEditionRegle(r);
        }
      });
      td.appendChild(v);
      const erreur = el("p", "erreur-champ");
      erreur.id = base + "-erreur";
      td.appendChild(erreur);
      const tdc = cellule(tr, "regle-categorie", null, "Catégorie");
      const lc = el("label", "visuellement-cache", "Catégorie de la règle");
      lc.htmlFor = base + "-categorie";
      tdc.appendChild(lc);
      const sel = controleDe(cle(el("select"), base + "-categorie"), entite);
      sel.id = base + "-categorie";
      const actuelle = optionCategorieRegle(r);
      optionsCategorieRegle(sel, r.champ, actuelle === "");
      sel.value = brouillon ? brouillon.categorie : actuelle;
      const garder = () => { g.brouillon = { id: r.id, valeur: v.value, categorie: sel.value }; };
      v.addEventListener("input", garder);
      sel.addEventListener("change", garder);
      sel.addEventListener("keydown", (e) => {
        if (e.key === "Escape") {
          e.preventDefault();
          fermerEditionRegle(r);
        }
      });
      tdc.appendChild(sel);
    } else {
      cellule(tr, "regle-valeur", null, "Valeur").appendChild(el("span", "regle-texte", valeur)).dir = "auto";
      cellule(tr, "regle-categorie", r.categorie ? puceCategorie(r.categorie) : "Aucune", "Catégorie");
    }
    cellule(tr, "regle-origine", Object.prototype.hasOwnProperty.call(ORIGINES_REGLE, r.origine)
      ? ORIGINES_REGLE[r.origine] : "Inconnue", "Origine");
    cellule(tr, "regle-nombre", String(entierPositif(r.utilisations) ? r.utilisations : 0), "Utilisations");
    const tdActive = cellule(tr, "regle-active", null, "Active");
    const actions = cellule(tr, "regle-actions", null);
    if (!valide) return tr;
    const caseActive = controleDe(cle(el("input"), base + "-active"), entite);
    caseActive.id = base + "-active";
    caseActive.type = "checkbox";
    caseActive.checked = r.active === true;
    const lc = el("label", "visuellement-cache", "Règle active : " + valeur);
    lc.htmlFor = caseActive.id;
    caseActive.addEventListener("click", (e) => { if (occupe(caseActive)) e.preventDefault(); });
    caseActive.addEventListener("change", () => basculerRegle(r, caseActive));
    tdActive.appendChild(caseActive);
    tdActive.appendChild(lc);
    const groupe = el("div", "actions regle-boutons");
    if (edition) {
      groupe.appendChild(controleDe(bouton("Enregistrer", "principal", base + "-enregistrer", () => enregistrerRegle(r)),
        entite));
      groupe.appendChild(controleDe(bouton("Annuler", "discret", base + "-annuler", () => fermerEditionRegle(r)), entite));
    } else {
      const m = controleDe(bouton("Modifier", "", base + "-modifier", () => ouvrirEditionRegle(r)), entite);
      m.setAttribute("aria-label", "Modifier la règle « " + valeur + " »");
      groupe.appendChild(m);
      groupe.appendChild(boutonSupprimer("la règle « " + valeur + " »", base + "-supprimer", entite,
        () => supprimerRegle(r)));
    }
    actions.appendChild(groupe);
    return tr;
  }

  function ouvrirEditionRegle(r) {
    Object.assign(etat.reglages, { edition: r.id, brouillon: null });
    dessinerRegles();
    $("g-" + r.id + "-valeur").focus();
  }

  function fermerEditionRegle(r) {
    Object.assign(etat.reglages, { edition: null, brouillon: null });
    dessinerRegles();
    const m = parCle($("regles-liste"), "g-" + r.id + "-modifier");
    if (m) m.focus();
  }

  function remplacerRegle(nouvelle) {
    const g = etat.reglages;
    g.regles = g.regles.map((x) => (x.id === nouvelle.id ? nouvelle : x));
  }

  function regleRendue(r, id) {
    if (!objet(r.regle) || r.regle.id !== id) throw new ErreurApi("format", 200, MESSAGES.format);
    return r.regle;
  }

  function enregistrerRegle(r) {
    const base = "g-" + r.id;
    const v = $(base + "-valeur"), sel = $(base + "-categorie"), zone = $(base + "-erreur");
    if (!v || !sel || entitesOccupees.has("regle-" + r.id)) return;
    const valeur = v.value.trim(), categorie = sel.value, change = valeur !== ligne(r.valeur);
    const mv = change ? erreurValeurRegle(r.champ, valeur) : null;
    const m = mv || (categorie ? null : "Choisissez une catégorie.");
    zone.textContent = m || "";
    if (m) {
      const champ = mv ? v : sel;
      champ.setAttribute("aria-invalid", "true");
      champ.focus();
      return;
    }
    const corps = {};
    if (change) corps.valeur = valeur;
    const voulue = categorie === AUCUNE ? null : categorie;
    if (voulue !== r.categorie) corps.categorie = voulue;
    if (!Object.keys(corps).length) {
      fermerEditionRegle(r);
      annoncer("Aucune modification.");
      return;
    }
    enAction("regle-" + r.id, async () => {
      try {
        const nouvelle = regleRendue(await api("POST", adresseId("/api/regle/", r.id), corps), r.id);
        remplacerRegle(nouvelle);
        fermerEditionRegle(nouvelle);
        annoncer("Règle modifiée : " + (ligne(nouvelle.valeur) || "(vide)") + " → " +
          libelleCategorieRegle(nouvelle.categorie) + ".");
      } catch (e) {
        signalerConnexion(e);
        annoncer(messageErreur(e), true);
        const z = $(base + "-erreur");
        if (!z) return;
        z.textContent = messageErreur(e);
        const champ = e instanceof ErreurApi && e.champ === "categorie" ? $(base + "-categorie") : $(base + "-valeur");
        champ.setAttribute("aria-invalid", "true");
        champ.focus();
      }
    });
  }

  function basculerRegle(r, caseActive) {
    const voulu = caseActive.checked;
    if (etat.arrete) {
      caseActive.checked = !voulu;
      return;
    }
    enAction("regle-" + r.id, async () => {
      try {
        const nouvelle = regleRendue(await api("POST", adresseId("/api/regle/", r.id), { active: voulu }), r.id);
        remplacerRegle(nouvelle);
        dessinerRegles();
        annoncer((nouvelle.active === true ? "Règle activée : " : "Règle désactivée : ") +
          (ligne(nouvelle.valeur) || "(vide)") + ".");
      } catch (e) {
        caseActive.checked = !voulu;
        signalerConnexion(e);
        annoncer(messageErreur(e), true);
      }
    });
  }

  function supprimerRegle(r) {
    enAction("regle-" + r.id, async () => {
      try {
        await api("POST", adresseId("/api/regle/", r.id, "/supprimer"));
        const g = etat.reglages;
        g.regles = g.regles.filter((x) => x.id !== r.id);
        if (g.edition === r.id) g.edition = null;
        dessinerRegles();
        annoncer("Règle supprimée : " + (ligne(r.valeur) || "(vide)") + ".");
      } catch (e) {
        signalerConnexion(e);
        annoncer(messageErreur(e), true);
      }
    });
  }

  const CHAMPS_NOUVELLE_REGLE = ["nr-champ", "nr-valeur", "nr-categorie"];

  function ajouterRegle() {
    if (entitesOccupees.has("nouvelle-regle")) return;
    const champ = $("nr-champ").value, valeur = $("nr-valeur").value.trim(), categorie = $("nr-categorie").value;
    const erreurs = {};
    const m = erreurValeurRegle(champ, valeur);
    if (m) erreurs["nr-valeur"] = m;
    if (!categorie) erreurs["nr-categorie"] = "Choisissez une catégorie.";
    marquerErreurs(CHAMPS_NOUVELLE_REGLE, erreurs);
    $("nr-erreur").textContent = "";
    const premier = CHAMPS_NOUVELLE_REGLE.find((id) => erreurs[id]);
    if (premier) {
      $(premier).focus();
      return;
    }
    enAction("nouvelle-regle", async () => {
      try {
        const r = await api("POST", "/api/regles",
          { champ, valeur, categorie: categorie === AUCUNE ? null : categorie });
        if (!objet(r.regle) || !idValide(r.regle.id)) throw new ErreurApi("format", 200, MESSAGES.format);
        const g = etat.reglages;
        g.regles = g.regles.filter((x) => x.id !== r.regle.id).concat([r.regle]);
        dessinerRegles();
        $("nr-valeur").value = "";
        annoncer("Règle ajoutée : " + (ligne(r.regle.valeur) || "(vide)") + " → " +
          libelleCategorieRegle(r.regle.categorie) + ".");
      } catch (e) {
        signalerConnexion(e);
        annoncer(messageErreur(e), true);
        const champServeur = e instanceof ErreurApi && e.genre === "http"
          ? (e.champ || (e.statut === 409 ? "valeur" : null)) : null;
        const id = CHAMPS_NOUVELLE_REGLE.includes("nr-" + champServeur) ? "nr-" + champServeur : null;
        marquerErreurs(CHAMPS_NOUVELLE_REGLE, id ? { [id]: e.message } : {});
        $("nr-erreur").textContent = id ? "" : messageErreur(e);
        if (id) $(id).focus();
      }
    });
  }

  /* ---- Journal des alertes (lecture seule) ---- */

  const COUCHES = {
    porte: "Porte d'entrée", pj: "Pièces jointes", extraction: "Extraction du texte", expediteur: "Expéditeur",
    masquage: "Masquage des données", sentinelle: "Contrôle de l'IA", garde_fou: "Garde-fou de l'IA",
  };

  async function chargerAlertes(page) {
    const a = etat.reglages.alertes;
    const numero = ++a.numero;
    const voulue = Number.isSafeInteger(page) && page > 0 ? page : 1;
    const liste = $("alertes-liste");
    chargement(liste, 3);
    $("alertes-page").textContent = "";
    occuper([$("alertes-precedente"), $("alertes-suivante")], true);
    try {
      const r = await api("GET", "/api/alertes?page=" + voulue);
      if (numero !== a.numero) return;
      masquerBandeau();
      const alertes = tableau(r.alertes).filter(objet);
      a.pages = Number.isSafeInteger(r.pages) && r.pages > 0 ? r.pages : 1;
      a.page = Math.min(Number.isSafeInteger(r.page) && r.page > 0 ? r.page : voulue, a.pages);
      const total = entierPositif(r.total) ? r.total : alertes.length;
      vider(liste);
      liste.removeAttribute("aria-busy");
      if (!alertes.length) etatVide(liste, "Aucune alerte de sécurité enregistrée.");
      for (const x of alertes) liste.appendChild(ligneAlerte(x));
      $("alertes-resume").textContent = total > 0 ? pluriel(total, "alerte", "alertes") : "";
      $("alertes-page").textContent = "Page " + a.page + " sur " + a.pages;
    } catch (e) {
      if (numero !== a.numero) return;
      signalerConnexion(e);
      vider(liste);
      liste.removeAttribute("aria-busy");
      etatVide(liste, "Le journal n'a pas pu être chargé : " + messageErreur(e));
      $("alertes-resume").textContent = "";
    }
    finirPagination(liste, a, ["alertes-precedente", "alertes-suivante"]);
  }

  function changerPageAlertes(ecart, b) {
    if (occupe(b)) return;
    const a = etat.reglages.alertes;
    const page = a.page + ecart;
    if (page >= 1 && page <= a.pages) chargerAlertes(page);
  }

  function ligneAlerte(x) {
    const base = "a-" + (idValide(x.id) ? x.id : "x");
    const li = cle(el("li", "alerte"), base);
    const g = Object.prototype.hasOwnProperty.call(GRAVITES, x.gravite) ? x.gravite : null;
    const tete = el("div", "alerte-tete");
    tete.appendChild(el("span", "gravite gravite-" + (g || "inconnue"), g ? GRAVITES[g] : "Inconnue"));
    tete.appendChild(el("span", "alerte-raison", raisonAlerte(x)));
    li.appendChild(tete);
    const meta = el("div", "alerte-meta");
    const d = lireDate(x.date);
    if (d) meta.appendChild(elementDate(x.date, "date", dateLongue));
    const couche = typeof x.couche === "string" ? x.couche : "";
    if (couche) {
      meta.appendChild(el("span", "alerte-couche",
        Object.prototype.hasOwnProperty.call(COUCHES, couche) ? COUCHES[couche] : ligne(couche)));
    }
    const objetTexte = ligne(x.objet);
    if (objetTexte) {
      const o = el("span", "alerte-objet", objetTexte);
      o.dir = "auto";
      meta.appendChild(o);
    }
    if (idValide(x.email_id)) {
      const b = bouton("Ouvrir l'e-mail", "discret", base + "-email", () => ouvrirDetail(x.email_id, b));
      meta.appendChild(b);
    }
    li.appendChild(meta);
    return li;
  }

  /* ---- Vues ---- */

  const VUES = { tableau: "Tableau de bord", emails: "Tous les e-mails", calendrier: "Calendrier", reglages: "Réglages" };

  function vueDemandee() {
    const h = window.location.hash;
    if (h === "" || h === "#") return "tableau";
    const v = h.slice(1);
    return Object.prototype.hasOwnProperty.call(VUES, v) ? v : null;   /* « #contenu » (évitement)… */
  }

  function afficherVue() {
    const vue = vueDemandee();
    if (vue === null) return;
    etat.vue = vue;
    for (const v of Object.keys(VUES)) {
      $("vue-" + v).hidden = v !== vue;
      if (v === vue) $("lien-" + v).setAttribute("aria-current", "page");
      else $("lien-" + v).removeAttribute("aria-current");
    }
    document.title = VUES[vue] + " – SupMail";
    if (vue === "emails" && !etat.liste.chargee) chargerListe();
    if (vue === "calendrier" && !etat.cal.chargee) chargerCalendrier();
    if (vue === "reglages") {
      if (!etat.reglages.chargee) chargerReglages();
      else if (!etat.reglages.reglesAJour) chargerRegles();
    }
    if (vue === "tableau") enregistrerVisite();
  }

  /* Retour sur l'onglet : actualisation (suspendue tant qu'il était caché), puis visite. */
  function surVisibilite() {
    if (document.hidden === true) return;
    chargerTableau(true).then(enregistrerVisite);
  }

  /* ---- Démarrage ---- */

  function lireJeton() {
    for (const m of document.getElementsByTagName("meta")) {
      if (m.getAttribute("name") === "jeton") return m.getAttribute("content") || "";
    }
    return "";
  }

  function demarrer() {
    etat.jeton = lireJeton();
    $("actualiser").addEventListener("click", () => actualiser(false));
    $("detail-fermer").addEventListener("click", fermerDetail);
    $("filtre-statut").addEventListener("change", changerFiltre);
    $("filtre-categorie").addEventListener("change", changerFiltre);
    $("page-precedente").addEventListener("click", () => changerPage(-1, $("page-precedente")));
    $("page-suivante").addEventListener("click", () => changerPage(1, $("page-suivante")));
    $("cal-mois").addEventListener("click", () => changerModeCalendrier("mois"));
    $("cal-semaine").addEventListener("click", () => changerModeCalendrier("semaine"));
    $("cal-precedent").addEventListener("click", () => deplacerCalendrier(-1));
    $("cal-suivant").addEventListener("click", () => deplacerCalendrier(1));
    $("cal-aujourdhui").addEventListener("click", calendrierAujourdhui);
    $("cal-exporter").addEventListener("click", exporterCalendrier);
    $("cal-fiche-fermer").addEventListener("click", fermerFiche);
    document.addEventListener("keydown", (e) => {
      if (e.key !== "Escape" || e.defaultPrevented) return;
      if (!$("detail").hidden) {
        e.preventDefault();
        fermerDetail();
      } else if (etat.vue === "calendrier" && !$("cal-fiche").hidden) {
        e.preventDefault();
        if (etat.cal.edition) fermerEdition();
        else fermerFiche();
      }
    });
    construireReglages();
    $("reglages-formulaire").addEventListener("submit", (e) => {
      e.preventDefault();
      enregistrerReglages();
    });
    $("nr-champ").addEventListener("change", remplirCategoriesRegle);
    $("nouvelle-regle").addEventListener("submit", (e) => {
      e.preventDefault();
      ajouterRegle();
    });
    $("alertes-precedente").addEventListener("click", () => changerPageAlertes(-1, $("alertes-precedente")));
    $("alertes-suivante").addEventListener("click", () => changerPageAlertes(1, $("alertes-suivante")));
    window.addEventListener("hashchange", afficherVue);
    document.addEventListener("visibilitychange", surVisibilite);
    for (const id of ["a-faire-liste", "a-verifier-liste", "quarantaine-liste"]) chargement($(id), 3);
    $("nouveautes-liste").setAttribute("aria-busy", "true");
    afficherVue();
    remplirFiltreCategories();
    remplirCategoriesRegle();
    chargerCategories().then(() => chargerTableau(false));
    etat.minuterie = setInterval(() => chargerTableau(true), ACTUALISATION_MS);
  }

  demarrer();
})();
