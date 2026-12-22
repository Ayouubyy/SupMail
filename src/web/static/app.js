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
  const DECALAGE_TUNIS_MS = 60 * 60000;
  const JOUR_MS = 86400000;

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
    constructor(genre, statut, message) {
      super(message);
      this.genre = genre;          /* "reseau", "jeton", "http" ou "format" */
      this.statut = statut;
    }
  }

  function messageStatut(statut) {
    if (statut === 404) return "Introuvable.";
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
    if (!reponse.ok) {
      const message = objet(donnees) && typeof donnees.erreur === "string" && donnees.erreur
        ? ligne(donnees.erreur) : messageStatut(reponse.status);
      throw new ErreurApi("http", reponse.status, message);
    }
    if (!objet(donnees)) throw new ErreurApi("format", reponse.status, MESSAGES.format);
    return donnees;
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
    return $(etat.vue === "emails" ? "titre-emails" : "titre-tableau");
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
   * annulé en sort), fiche de l'e-mail. */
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

  function ligneEvenement(evt) {
    const valide = idValide(evt.id);
    const base = "e-" + (valide ? evt.id : "x");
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
    if (valide) {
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

  /* ---- Tableau de bord ---- */

  function dessinerTableau(t) {
    dessinerNouveautes(t);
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
  function finirPagination(liste) {
    const l = etat.liste;
    const boutons = [[$("page-precedente"), l.page <= 1], [$("page-suivante"), l.page >= l.pages]];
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

  /* ---- Vues ---- */

  function vueDemandee() {
    const h = window.location.hash;
    if (h === "#emails") return "emails";
    if (h === "#tableau" || h === "" || h === "#") return "tableau";
    return null;                                      /* « #contenu » (lien d'évitement)… */
  }

  function afficherVue() {
    const vue = vueDemandee();
    if (vue === null) return;
    etat.vue = vue;
    $("vue-tableau").hidden = vue !== "tableau";
    $("vue-emails").hidden = vue !== "emails";
    for (const [id, v] of [["lien-tableau", "tableau"], ["lien-emails", "emails"]]) {
      if (v === vue) $(id).setAttribute("aria-current", "page");
      else $(id).removeAttribute("aria-current");
    }
    document.title = (vue === "emails" ? "Tous les e-mails" : "Tableau de bord") + " – SupMail";
    if (vue === "emails" && !etat.liste.chargee) chargerListe();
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
    document.addEventListener("keydown", (e) => {
      if (e.key === "Escape" && !e.defaultPrevented && !$("detail").hidden) {
        e.preventDefault();
        fermerDetail();
      }
    });
    window.addEventListener("hashchange", afficherVue);
    document.addEventListener("visibilitychange", surVisibilite);
    for (const id of ["a-faire-liste", "a-verifier-liste", "quarantaine-liste"]) chargement($(id), 3);
    $("nouveautes-liste").setAttribute("aria-busy", "true");
    afficherVue();
    remplirFiltreCategories();
    chargerCategories().then(() => chargerTableau(false));
    etat.minuterie = setInterval(() => chargerTableau(true), ACTUALISATION_MS);
  }

  demarrer();
})();
