"use strict";
/*
 * fausse_api.js — fausse API JSON du tableau de bord, selon le contrat partagé avec le serveur
 * (routes /api/tableau, /api/categories, /api/emails, /api/email/<id>, actions POST, /api/visite).
 *
 * Elle joue aussi le rôle de src/web/serveur.c : sans le bon jeton dans X-SupMail-Jeton, 403.
 * Chaque requête est notée dans `requetes` ({ methode, url, entetes, corps }). Réglages :
 *   panne      "reseau" (fetch rejeté, serveur arrêté) ou un statut HTTP forcé (403, 500…) ;
 *   retenir    vrai : les réponses attendent liberer() (état « chargement ») ;
 *   surRequete fonction appelée à l'arrivée de chaque requête ;
 *   visiteRenvoyee  instant renvoyé par POST /api/visite, s'il doit différer, par sa forme, de
 *              celui que GET /api/tableau donne ensuite (VISITE_ENREGISTREE).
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

function reponse(statut, corps) {
  const texte = typeof corps === "string" ? corps : JSON.stringify(corps);
  return {
    ok: statut >= 200 && statut < 300,
    status: statut,
    text: () => Promise.resolve(texte),
    json: () => Promise.resolve(JSON.parse(texte)),
  };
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
      return Promise.resolve(reponse(r[0], r[1]));
    };
    if (this.retenir) {
      return new Promise((resoudre, rejeter) => {
        this.enAttente.push(() => executer().then(resoudre, rejeter));
      });
    }
    return executer();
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
    if (!get && m) return [200, { ok: true }];
    return [404, { erreur: "Adresse inconnue." }];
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

module.exports = { FausseApi, JETON, VISITE_ENREGISTREE, CATEGORIES, courriel };
