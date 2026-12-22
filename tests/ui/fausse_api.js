"use strict";
/*
 * fausse_api.js — fausse API JSON du tableau de bord, selon le contrat partagé avec le serveur
 * (routes /api/tableau, /api/categories, /api/emails, /api/email/<id>, actions POST, /api/visite ;
 * phase 5 : /api/evenements, /api/evenement/<id>, /api/calendrier.ics, /api/regles, /api/regle/<id>…,
 * /api/reglages, /api/alertes).
 *
 * Elle joue aussi le rôle de src/web/serveur.c : sans le bon jeton dans X-SupMail-Jeton, 403.
 * Chaque requête est notée dans `requetes` ({ methode, url, entetes, corps }). Réglages :
 *   panne      "reseau" (fetch rejeté, serveur arrêté) ou un statut HTTP forcé (403, 500…) ;
 *   retenir    vrai : les réponses attendent liberer() (état « chargement ») ;
 *   surRequete fonction appelée à l'arrivée de chaque requête ;
 *   visiteRenvoyee  instant renvoyé par POST /api/visite, s'il doit différer, par sa forme, de
 *              celui que GET /api/tableau donne ensuite (VISITE_ENREGISTREE) ;
 *   erreurs    { "<méthode> <chemin>": [statut, corps] } : réponse forcée pour cette route
 *              (ex. { "POST /api/evenement/12": [400, { erreur, champ }] }).
 * libererUne() rend seulement la plus ancienne réponse retenue.
 */

const JETON = "0123456789abcdef0123456789abcdef";
const VISITE_ENREGISTREE = "2026-12-03T10:00:05+01:00";

const CATEGORIES = [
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

function courriel(id, champs) {
  return Object.assign({
    id,
    expediteur: "Club GDG <gdg@supcom.tn>",
    objet: "Objet " + id,
    date: "2026-12-02T09:00:00+01:00",
    statut: "traite",
    suspect: false,
    categorie: "CLUB",
    confiance: 0.8,
    etiquettes: [],
    justification: null,
    source: "regle",
    ignore: false,
  }, champs || {});
}

const EXAMEN_SIGNAL = {
  id: 12, email_id: 5, titre: "Examen de traitement du signal",
  debut: "2026-12-04T09:00:00+01:00", fin: "2026-12-04T11:00:00+01:00", journee: false,
  lieu: "Amphi A", type: "examen", priorite: "haute", source: "ics", annule: false,
};

/* Calendrier : décembre 2026 (aujourd'hui : jeudi 3). 16 est retenu (e-mail SUSPECT), 15 annulé,
 * 17 dure deux jours (30 novembre et 1er décembre, fin exclue). */
function evenementsType() {
  return [
    Object.assign({ retenu: false }, EXAMEN_SIGNAL),
    { id: 13, email_id: 9, titre: "Rendu du TP réseaux", debut: "2026-12-08T00:00:00+01:00", fin: null,
      journee: true, lieu: null, type: "devoir", priorite: "normale", source: "texte", annule: false,
      retenu: false },
    { id: 14, email_id: 10, titre: "Atelier Git", debut: "2026-12-10T14:00:00+01:00",
      fin: "2026-12-10T16:00:00+01:00", journee: false, lieu: "Salle B12", type: "atelier",
      priorite: "basse", source: "ics", annule: false, retenu: false },
    { id: 15, email_id: 11, titre: "Soirée d'intégration", debut: "2026-12-15T18:00:00+01:00", fin: null,
      journee: false, lieu: null, type: "autre", priorite: "basse", source: "ics", annule: true,
      retenu: false },
    { id: 16, email_id: 6, titre: "<img src=x onerror=alert(1)>\u202Efdp.exe",
      debut: "2026-12-03T14:00:00+01:00", fin: "2026-12-03T15:00:00+01:00", journee: false,
      lieu: "<b>Salle</b>", type: "examen", priorite: "haute", source: "texte", annule: true, retenu: true },
    { id: 17, email_id: null, titre: "Semaine d'accueil", debut: "2026-11-30T00:00:00+01:00",
      fin: "2026-12-02T00:00:00+01:00", journee: true, lieu: null, type: "autre", priorite: "basse",
      source: "ics", annule: false, retenu: false },
  ];
}

function reglesType() {
  return [
    { id: 1, champ: "expediteur", valeur: "scolarite@supcom.tn", categorie: "ADMINISTRATION", origine: "defaut",
      utilisations: 12, active: true },
    { id: 2, champ: "domaine", valeur: "supcom.tn", categorie: null, origine: "defaut", utilisations: 40,
      active: true },
    { id: 3, champ: "mot_cle", valeur: "<script>alert(1)</script>\u202E", categorie: "PUBLICITE",
      origine: "manuelle", utilisations: 0, active: false },
  ];
}

function propositionsType() {
  return [
    { id: 31, champ: "expediteur", valeur: "gdg.supcom@gmail.com", categorie: "CLUB", origine: "apprise",
      utilisations: 0, active: false, corrections: 3 },
    { id: 32, champ: "expediteur", valeur: "<img src=x onerror=alert(1)>\u202E@x.tn", categorie: "PUBLICITE",
      origine: "apprise", utilisations: 0, active: false, corrections: 4 },
  ];
}

const LIMITES = {
  taille_email_max_mo: { min: 1, max: 100 },
  taille_pj_max_mo: { min: 1, max: 80 },
  nb_pj_max: { min: 1, max: 80 },
  ratio_max: { min: 10, max: 400 },
  debit_max: { min: 1, max: 200 },
};

/* Clés lues au démarrage seulement (REGLAGES_REDEMARRAGE du serveur) : GET /api/reglages les nomme
 * toujours, POST seulement celles qu'il vient de changer. */
const REDEMARRAGE = ["dossier_depot"];

function reglagesType() {
  return {
    dossier_depot: "C:\\SupMail\\depot", modele_gguf: null, ia_active: true, ia_url: "http://127.0.0.1:8081",
    taille_email_max_mo: 25, taille_pj_max_mo: 20, nb_pj_max: 20, ratio_max: 100, debit_max: 50,
  };
}

/* 60 alertes, de la plus récente à la plus ancienne ; la première a un objet hostile, une sur
 * cinq n'a pas d'e-mail (débit). */
function alertesType() {
  const l = [];
  for (let i = 1; i <= 60; i++) {
    const sans = i % 5 === 0;
    l.push({
      id: 1000 - i, email_id: sans ? null : 5,
      objet: sans ? null : i === 1 ? "<img src=x onerror=alert(1)>\u202E" : "Objet " + i,
      date: "2026-12-0" + (1 + (i % 3)) + "T08:" + String(i % 60).padStart(2, "0") + ":00+01:00",
      couche: sans ? "porte" : "pj", regle: sans ? "debit" : i === 2 ? "regle_future" : "zip_ratio",
      gravite: sans ? "basse" : "haute", detail: sans ? "" : "archive ZIP " + i + " pour 1",
    });
  }
  return l;
}

const CATEGORIES_RESUME = ["COURS", "DEVOIR", "EXAMEN", "ADMINISTRATION", "CLUB", "EVENEMENT", "OPPORTUNITE",
  "PERSONNEL", "PUBLICITE", "SUSPECT", "INCONNU"];

function resumeType() {
  const nouveautes = {};
  for (const c of CATEGORIES_RESUME) nouveautes[c] = 0;
  Object.assign(nouveautes, { COURS: 2, EXAMEN: 1, PUBLICITE: 2 });
  return {
    jour: "2026-12-03", total: 5, nouveautes,
    echeances: [Object.assign({}, EXAMEN_SIGNAL), Object.assign({}, evenementsType()[1])],
  };
}

const ICS = "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//SupMail//FR\r\nBEGIN:VEVENT\r\n" +
  "UID:12@supmail.local\r\nSUMMARY:Examen de traitement du signal\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n";

function tableauType() {
  return {
    derniere_visite: "2026-12-02T18:20:00+01:00",
    nouveautes: { COURS: 3, EXAMEN: 2, PUBLICITE: 5, INCONNU: 1 },
    a_faire: [
      Object.assign({}, EXAMEN_SIGNAL),
      { id: 13, email_id: 9, titre: "Rendu du TP réseaux", debut: "2026-12-08T00:00:00+01:00",
        fin: null, journee: true, lieu: null, type: "devoir", priorite: "normale", source: "texte",
        annule: false },
    ],
    a_verifier: [
      courriel(5, {
        expediteur: "Scolarité SUP'COM <scolarite@supcom.tn>",
        objet: "Convocation à l'examen de rattrapage",
        date: "2026-12-03T08:15:00+01:00", statut: "a_verifier", categorie: "EXAMEN", confiance: 0.55,
        etiquettes: ["examen", "convocation"], justification: "mot-clé « examen » dans l'objet",
      }),
      courriel(6, {
        expediteur: "Prof \u202Efdp.exe <x@y.tn>",
        objet: "<img src=x onerror=alert(1)>",
        date: "2026-12-01T14:00:00+01:00", statut: "a_verifier", categorie: null, confiance: null,
        etiquettes: ["<b>gras</b>"], justification: "<script>alert(1)</script>", source: null,
      }),
    ],
    quarantaine: [
      Object.assign(courriel(7, {
        expediteur: "Scolarite <scolarite@supc0m.tn>", objet: "Votre attestation",
        date: "2026-12-03T07:40:00+01:00", statut: "quarantaine", suspect: true, categorie: "SUSPECT",
        confiance: 1, source: "regle",
      }), {
        alertes: [
          { couche: "pj", regle: "zip_ratio", gravite: "haute", detail: "archive ZIP 1 200 pour 1" },
          { couche: "expediteur", regle: "domaine_sosie", gravite: "haute",
            detail: "domaine sosie supc0m.tn" },
          { couche: "inconnue", regle: "regle_future", gravite: "moyenne", detail: "détail futur" },
        ],
      }),
    ],
    regles_proposees: propositionsType(),
    resume: resumeType(),
  };
}

function detailType(id) {
  if (id !== 5) return null;
  return {
    email: tableauType().a_verifier[0],
    extrait: "Bonjour,\nVous êtes convoqué(e) à l'examen de rattrapage.\nContact : [TEL_1]",
    pieces: [
      { nom: "convocation.pdf", taille: 48213, type_reel: "pdf", verdict: "sain", raison: null },
      { nom: "devoir.pdf.exe", taille: 1024, type_reel: "exe", verdict: "bloque",
        raison: "double extension .pdf.exe" },
    ],
    alertes: [{ couche: "extraction", regle: "texte_cache", gravite: "basse", detail: "2 blocs cachés" }],
    evenements: [Object.assign({}, EXAMEN_SIGNAL)],
  };
}

function tousLesCourriels() {
  const l = [];
  for (let i = 1; i <= 57; i++) {
    l.push(courriel(100 + i, {
      objet: "Message " + i,
      statut: i % 3 === 0 ? "a_verifier" : "traite",
      categorie: i % 2 === 0 ? "EXAMEN" : "COURS",
      date: "2026-11-" + String(1 + (i % 28)).padStart(2, "0") + "T10:00:00+01:00",
    }));
  }
  return l;
}

function reponse(statut, corps, type) {
  const texte = typeof corps === "string" ? corps : JSON.stringify(corps);
  const t = type || (typeof corps === "string" ? "text/plain; charset=utf-8" : "application/json");
  return {
    ok: statut >= 200 && statut < 300,
    status: statut,
    headers: { get: (nom) => (String(nom).toLowerCase() === "content-type" ? t : null) },
    text: () => Promise.resolve(texte),
    json: () => Promise.resolve(JSON.parse(texte)),
    blob: () => Promise.resolve(new Blob([texte], { type: t })),
  };
}

/* Mêmes contrôles que le serveur (contrat de la phase 5), en plus simple. */
const CONTROLES = /[\u0000-\u001F\u007F-\u009F]/;

function texteValide(v, max) {
  return typeof v === "string" && [...v].length <= max && !CONTROLES.test(v);
}

function jourTunis(instant) {
  return Math.floor((instant + 3600000) / 86400000);
}

const MAINTENANT = Date.parse("2026-12-03T10:00:00+01:00");
const AN_MS = 366 * 86400000;

function parametres(requete) {
  const p = {};
  for (const morceau of requete.split("&")) {
    if (!morceau) continue;
    const [cle, valeur] = morceau.split("=");
    p[cle] = decodeURIComponent(valeur || "");
  }
  return p;
}

/* Comme le serveur : domaine d'au moins deux étiquettes de 1 à 63 caractères [a-z0-9-] sans tiret au
 * bord, 253 en tout ; adresse : partie locale de 1 à 64 caractères ASCII visibles sans
 * « "(),:;<>[\] », 254 en tout ; mot-clé de 2 à 64 points de code ; catégorie : jamais SUSPECT,
 * null pour un domaine seulement. */
function domaineValide(d) {
  const l = d.split(".");
  return d.length <= 253 && l.length >= 2 && l.every((e) => /^[a-z0-9]([a-z0-9-]{0,61}[a-z0-9])?$/i.test(e));
}

function adresseValide(a) {
  const i = a.indexOf("@"), locale = a.slice(0, i);
  return i > 0 && i <= 64 && a.length <= 254 && /^[!-~]+$/.test(locale) && !/["(),:;<>[\]\\]/.test(locale) &&
    domaineValide(a.slice(i + 1));
}

function erreurValeurRegle(champ, valeur) {
  const v = typeof valeur === "string" ? valeur : "";
  const ok = typeof valeur === "string" && (champ === "expediteur" ? adresseValide(v)
    : champ === "domaine" ? domaineValide(v) : texteValide(v.trim(), 64) && [...v.trim()].length >= 2);
  return ok ? null : [400, { erreur: "Valeur refusée.", champ: "valeur" }];
}

function erreurCategorieRegle(champ, categorie) {
  const permise = categorie === null ? champ === "domaine"
    : categorie !== "SUSPECT" && CATEGORIES.some((c) => c.nom === categorie);
  return permise ? null : [400, { erreur: "Catégorie refusée.", champ: "categorie" }];
}

function validerRegle(champ, valeur, categorie) {
  if (!["expediteur", "domaine", "mot_cle"].includes(champ)) return [400, { erreur: "Champ inconnu.", champ: "champ" }];
  return erreurValeurRegle(champ, valeur) || erreurCategorieRegle(champ, categorie);
}

class FausseApi {
  constructor() {
    this.tableau = tableauType();
    this.nouveautesApresVisite = {};
    this.courriels = tousLesCourriels();
    this.requetes = [];
    this.panne = null;
    this.panneUrl = null;          /* expression régulière : panne limitée à ces adresses */
    this.retenir = false;
    this.enAttente = [];
    this.surRequete = null;
    this.erreurListe = null;       /* { statut, erreur } pour GET /api/emails */
    this.visiteRenvoyee = null;
    this.evenements = evenementsType();
    this.regles = reglesType();
    this.reglages = reglagesType();
    this.alertes = alertesType();
    this.erreurs = {};
    this.prochainId = 40;
  }

  fetch(url, options) {
    const o = options || {};
    const entetes = {};
    for (const [k, v] of Object.entries(o.headers || {})) entetes[k.toLowerCase()] = String(v);
    const req = {
      methode: String(o.method || "GET").toUpperCase(),
      url: String(url),
      entetes,
      corps: o.body === undefined || o.body === null ? null : String(o.body),
    };
    this.requetes.push(req);
    if (this.surRequete) this.surRequete(req);
    const executer = () => {
      const enPanne = this.panne !== null && (!this.panneUrl || this.panneUrl.test(req.url));
      if (enPanne && this.panne === "reseau") return Promise.reject(new TypeError("Failed to fetch"));
      if (enPanne) return Promise.resolve(reponse(this.panne, this.panne === 403 ? "Accès refusé.\n"
        : { erreur: "Base de données indisponible." }));
      const r = this.repondre(req);
      return Promise.resolve(reponse(r[0], r[1], r[2]));
    };
    if (this.retenir) {
      return new Promise((resoudre, rejeter) => {
        this.enAttente.push(() => executer().then(resoudre, rejeter));
      });
    }
    return executer();
  }

  libererUne() {
    const f = this.enAttente.shift();
    if (f) f();
  }

  liberer() {
    this.retenir = false;
    const l = this.enAttente;
    this.enAttente = [];
    for (const f of l) f();
  }

  /* Détail : l'e-mail 5 complet ; un e-mail de la liste complète, sans pièce ni alerte ;
   * l'e-mail 7 (quarantaine) répond 404. this.extrait remplace l'extrait s'il est défini. */
  detail(id) {
    let d = detailType(id);
    if (!d) {
      const e = this.courriels.find((x) => x.id === id);
      if (!e) return null;
      d = { email: Object.assign({}, e), extrait: "Texte de l'e-mail " + id, pieces: [], alertes: [],
        evenements: [] };
    }
    if (this.extrait !== undefined) d.extrait = this.extrait;
    return d;
  }

  trouver(id) {
    const t = this.tableau;
    return t.a_verifier.find((e) => e.id === id) || t.quarantaine.find((e) => e.id === id) ||
      this.courriels.find((e) => e.id === id) || null;
  }

  repondre(req) {
    if (req.entetes["x-supmail-jeton"] !== JETON) return [403, "Accès refusé.\n"];
    let corps = null;
    if (req.methode === "POST") {
      if (req.entetes["content-type"] !== "application/json") return [400, { erreur: "JSON attendu." }];
      try {
        corps = req.corps ? JSON.parse(req.corps) : {};
      } catch (e) {
        return [400, { erreur: "JSON invalide." }];
      }
    }
    const [chemin, requete] = req.url.split("?");
    const get = req.methode === "GET";
    const forcee = this.erreurs[req.methode + " " + chemin];
    if (forcee) return forcee;
    const p5 = this.phase5(req, chemin, requete || "", corps);
    if (p5) return p5;
    if (get && chemin === "/api/categories") return [200, { categories: CATEGORIES }];
    if (get && chemin === "/api/tableau") return [200, JSON.parse(JSON.stringify(this.tableau))];
    if (!get && chemin === "/api/visite") {
      this.tableau.derniere_visite = VISITE_ENREGISTREE;
      this.tableau.nouveautes = this.nouveautesApresVisite;
      return [200, { ok: true, derniere_visite: this.visiteRenvoyee || VISITE_ENREGISTREE }];
    }
    if (get && chemin === "/api/emails") return this.liste(requete || "");
    let m = /^\/api\/email\/([1-9][0-9]*)$/.exec(chemin);
    if (get && m) {
      const d = this.detail(Number(m[1]));
      return d ? [200, d] : [404, { erreur: "E-mail introuvable." }];
    }
    m = /^\/api\/email\/([1-9][0-9]*)\/(categorie|confirmer|ignorer)$/.exec(chemin);
    if (!get && m) {
      const e = this.trouver(Number(m[1]));
      if (!e) return [404, { erreur: "E-mail introuvable." }];
      const nouveau = Object.assign({}, e);
      delete nouveau.alertes;
      if (m[2] === "categorie") {
        if (!CATEGORIES.some((c) => c.nom === corps.categorie)) return [400, { erreur: "Catégorie inconnue." }];
        nouveau.categorie = corps.categorie;
        nouveau.source = "utilisateur";
        if (nouveau.statut !== "quarantaine") nouveau.statut = "traite";
      } else {
        nouveau.statut = "traite";
        if (m[2] === "ignorer") nouveau.ignore = true;
      }
      return [200, { ok: true, email: nouveau }];
    }
    m = /^\/api\/evenement\/([1-9][0-9]*)\/supprimer$/.exec(chemin);
    if (!get && m) {
      for (const e of this.evenements) if (e.id === Number(m[1])) Object.assign(e, { annule: true, retenu: false });
      return [200, { ok: true }];
    }
    return [404, { erreur: "Adresse inconnue." }];
  }

  /* Routes de la phase 5 ; null si la route n'en est pas une. */
  phase5(req, chemin, requete, corps) {
    const get = req.methode === "GET";
    const p = parametres(requete);
    if (get && chemin === "/api/evenements") {
      const re = /^\d{4}-\d{2}-\d{2}$/;
      if (!re.test(p.debut || "") || !re.test(p.fin || "")) return [400, { erreur: "Dates attendues." }];
      const d0 = jourTunis(Date.parse(p.debut + "T00:00:00+01:00"));
      const d1 = jourTunis(Date.parse(p.fin + "T00:00:00+01:00"));
      if (!(d1 > d0) || d1 - d0 > 62) return [400, { erreur: "Période de 62 jours au plus." }];
      const l = this.evenements.filter((e) => {
        const debut = Date.parse(e.debut), fin = e.fin ? Date.parse(e.fin) : NaN;
        const a = jourTunis(debut), b = fin > debut ? jourTunis(fin - 1) : a;
        return a < d1 && b >= d0;
      });
      return [200, { evenements: JSON.parse(JSON.stringify(l)) }];
    }
    let m = /^\/api\/evenement\/([1-9][0-9]*)$/.exec(chemin);
    if (!get && m) return this.modifierEvenement(Number(m[1]), corps);
    if (get && chemin === "/api/calendrier.ics") return [200, ICS, "text/calendar; charset=utf-8"];
    if (get && chemin === "/api/regles") return [200, { regles: JSON.parse(JSON.stringify(this.regles)) }];
    if (!get && chemin === "/api/regles") return this.ajouterRegle(corps);
    m = /^\/api\/regle\/([1-9][0-9]*)(?:\/(supprimer|activer|refuser))?$/.exec(chemin);
    if (!get && m) return this.agirRegle(Number(m[1]), m[2] || "", corps);
    if (get && chemin === "/api/reglages") {
      return [200, { reglages: Object.assign({}, this.reglages), limites: JSON.parse(JSON.stringify(LIMITES)),
        redemarrage_requis: REDEMARRAGE.slice() }];
    }
    if (!get && chemin === "/api/reglages") return this.changerReglages(corps);
    if (get && chemin === "/api/alertes") {
      const page = Math.max(1, Number(p.page) || 1);
      const pages = Math.max(1, Math.ceil(this.alertes.length / 50));
      return [200, { page, pages, total: this.alertes.length,
        alertes: this.alertes.slice((page - 1) * 50, page * 50) }];
    }
    return null;
  }

  modifierEvenement(id, corps) {
    const e = this.evenements.find((x) => x.id === id);
    if (!e) return [404, { erreur: "Événement introuvable." }];
    const n = Object.assign({}, e);
    for (const champ of ["titre", "lieu"]) {
      if (!(champ in corps)) continue;
      const v = corps[champ];
      if (champ === "lieu" && v === null) {
        n.lieu = null;
        continue;
      }
      if (!texteValide(v, 160) || (champ === "titre" && !v.trim())) return [400, { erreur: "Texte refusé.", champ }];
      n[champ] = v;
    }
    if ("journee" in corps) {
      if (typeof corps.journee !== "boolean") return [400, { erreur: "Booléen attendu.", champ: "journee" }];
      n.journee = corps.journee;
    }
    if ("debut" in corps) {
      const t = Date.parse(corps.debut);
      if (typeof corps.debut !== "string" || !Number.isFinite(t) || Math.abs(t - MAINTENANT) > AN_MS) {
        return [400, { erreur: "Date invalide.", champ: "debut" }];
      }
      n.debut = corps.debut;
    }
    if ("fin" in corps) {
      if (corps.fin !== null && (typeof corps.fin !== "string" || !Number.isFinite(Date.parse(corps.fin)))) {
        return [400, { erreur: "Date invalide.", champ: "fin" }];
      }
      n.fin = corps.fin;
    }
    if (n.fin !== null && n.fin !== undefined && Date.parse(n.fin) <= Date.parse(n.debut)) {
      return [400, { erreur: "La fin doit suivre le début.", champ: "fin" }];
    }
    n.source = "utilisateur";
    Object.assign(e, n);
    return [200, { ok: true, evenement: Object.assign({}, n) }];
  }

  ajouterRegle(corps) {
    const err = validerRegle(corps.champ, corps.valeur, corps.categorie);
    if (err) return err;
    if (this.regles.some((r) => r.champ === corps.champ && r.valeur.toLowerCase() === corps.valeur.toLowerCase())) {
      return [409, { erreur: "Cette règle existe déjà.", champ: "valeur" }];
    }
    const r = { id: this.prochainId++, champ: corps.champ, valeur: corps.valeur, categorie: corps.categorie,
      origine: "manuelle", utilisations: 0, active: true };
    this.regles.push(r);
    return [200, { ok: true, regle: Object.assign({}, r) }];
  }

  agirRegle(id, action, corps) {
    if (action === "activer" || action === "refuser") {
      const proposition = this.tableau.regles_proposees.find((x) => x.id === id);
      if (!proposition) return [404, { erreur: "Proposition introuvable." }];
      this.tableau.regles_proposees = this.tableau.regles_proposees.filter((x) => x.id !== id);
      if (action === "refuser") return [200, { ok: true }];
      const r = Object.assign({}, proposition, { active: true });
      delete r.corrections;
      this.regles.push(r);
      return [200, { ok: true, regle: Object.assign({}, r) }];
    }
    const r = this.regles.find((x) => x.id === id);
    if (!r) return [404, { erreur: "Règle introuvable." }];
    if (action === "supprimer") {
      this.regles = this.regles.filter((x) => x.id !== id);
      return [200, { ok: true }];
    }
    /* Comme le serveur, seuls les champs envoyés sont contrôlés. */
    const valeur = "valeur" in corps ? corps.valeur : r.valeur;
    const categorie = "categorie" in corps ? corps.categorie : r.categorie;
    const err = ("valeur" in corps && erreurValeurRegle(r.champ, valeur)) ||
      ("categorie" in corps && erreurCategorieRegle(r.champ, categorie));
    if (err) return err;
    if ("active" in corps && typeof corps.active !== "boolean") {
      return [400, { erreur: "Booléen attendu.", champ: "active" }];
    }
    Object.assign(r, { valeur, categorie }, "active" in corps ? { active: corps.active } : {});
    return [200, { ok: true, regle: Object.assign({}, r) }];
  }

  changerReglages(corps) {
    const n = Object.assign({}, this.reglages);
    for (const [cle, v] of Object.entries(corps)) {
      if (cle in LIMITES) {
        if (!Number.isSafeInteger(v) || v < LIMITES[cle].min || v > LIMITES[cle].max) {
          return [400, { erreur: "Valeur hors limites.", champ: cle }];
        }
      } else if (cle === "dossier_depot" || cle === "modele_gguf") {
        if (v !== null && (!texteValide(v, 260) || !/^([A-Za-z]:[\\/]|[\\/])/.test(v))) {
          return [400, { erreur: "Chemin absolu attendu.", champ: cle }];
        }
      } else if (cle === "ia_active") {
        if (typeof v !== "boolean") return [400, { erreur: "Booléen attendu.", champ: cle }];
      } else {
        return [400, { erreur: "Réglage inconnu.", champ: cle }];
      }
      n[cle] = v;
    }
    const redemarrage = REDEMARRAGE.filter((cle) => n[cle] !== this.reglages[cle]);
    this.reglages = n;
    return [200, { ok: true, reglages: Object.assign({}, n), redemarrage_requis: redemarrage }];
  }

  liste(requete) {
    if (this.erreurListe) return [this.erreurListe.statut, { erreur: this.erreurListe.erreur }];
    const p = {};
    for (const morceau of requete.split("&")) {
      if (!morceau) continue;
      const [cle, valeur] = morceau.split("=");
      p[cle] = decodeURIComponent(valeur || "");
    }
    const statuts = ["recu", "traite", "a_verifier", "quarantaine"];
    if (p.statut && !statuts.includes(p.statut)) return [400, { erreur: "Statut inconnu." }];
    if (p.categorie && !CATEGORIES.some((c) => c.nom === p.categorie)) {
      return [400, { erreur: "Catégorie inconnue." }];
    }
    const l = this.courriels.filter((e) => (!p.statut || e.statut === p.statut) &&
      (!p.categorie || e.categorie === p.categorie));
    const page = Math.max(1, Number(p.page) || 1);
    const pages = Math.max(1, Math.ceil(l.length / 50));
    return [200, { page, pages, total: l.length, emails: l.slice((page - 1) * 50, page * 50) }];
  }
}

module.exports = { FausseApi, JETON, VISITE_ENREGISTREE, CATEGORIES, LIMITES, ICS, courriel };
