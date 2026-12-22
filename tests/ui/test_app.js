"use strict";
/*
 * test_app.js — tests de l'interface du tableau de bord (make test-ui).
 *
 * src/web/static/app.js tourne dans un contexte vm de Node.js, sur le document construit à partir
 * de src/web/static/index.html (faux_dom.js), avec une fausse API qui suit le contrat
 * (fausse_api.js), une horloge fixe (3 décembre 2026, 10:00 à Tunis) et des minuteries tenues à
 * la main. Aucun navigateur, aucune dépendance : node tests/ui/test_app.js.
 */
const fs = require("fs");
const path = require("path");
const vm = require("vm");
const assert = require("assert/strict");
const { Evenement, Fenetre, lireHtml } = require("./faux_dom");
const { FausseApi, JETON, VISITE_ENREGISTREE, ICS, courriel } = require("./fausse_api");

const RACINE = path.join(__dirname, "..", "..");
const HTML = fs.readFileSync(path.join(RACINE, "src", "web", "static", "index.html"), "utf8");
const APP = fs.readFileSync(path.join(RACINE, "src", "web", "static", "app.js"), "utf8");
const MAINTENANT = Date.parse("2026-12-03T10:00:00+01:00");

/* Adresses que app.js a le droit d'appeler : identifiants numériques seulement. */
const ADRESSES_PERMISES = new RegExp("^/api/(tableau|categories|visite|reglages|regles|calendrier\\.ics" +
  "|emails\\?(statut=[a-z_]+&)?(categorie=[A-Z]+&)?page=[1-9][0-9]*" +
  "|email/[1-9][0-9]*(/(categorie|confirmer|ignorer))?" +
  "|evenement/[1-9][0-9]*(/supprimer)?" +
  "|evenements\\?debut=[0-9]{4}-[0-9]{2}-[0-9]{2}&fin=[0-9]{4}-[0-9]{2}-[0-9]{2}" +
  "|regle/[1-9][0-9]*(/(supprimer|activer|refuser))?" +
  "|alertes\\?page=[1-9][0-9]*)$");

/* ---- Page ---- */

function ouvrir(reglages) {
  const r = reglages || {};
  const doc = lireHtml(HTML.replace("{{JETON}}", r.jeton === undefined ? JETON : r.jeton));
  doc.hidden = !!r.cache;                                /* onglet en arrière-plan */
  const api = new FausseApi();
  if (r.preparer) r.preparer(api);
  const fenetre = new Fenetre(doc);
  const minuteries = [];
  let numero = 1;
  const programmer = (repete) => (f, ms) => {
    if (typeof f !== "function") throw new Error("minuterie avec une chaîne");
    const id = numero++;
    minuteries.push({ id, f, ms, repete });
    return id;
  };
  const annuler = (id) => {
    const i = minuteries.findIndex((m) => m.id === id);
    if (i >= 0) minuteries.splice(i, 1);
  };
  const location = { hash: r.hash || "", rechargements: 0, reload() { this.rechargements++; } };
  /* Téléchargements : objets passés à URL.createObjectURL, adresses révoquées. */
  const telechargements = { objets: [], revoques: [] };
  const URLFausse = {
    createObjectURL: (b) => {
      telechargements.objets.push(b);
      return "blob:supmail/" + telechargements.objets.length;
    },
    revokeObjectURL: (u) => { telechargements.revoques.push(u); },
  };
  Object.assign(fenetre, {
    document: doc,
    fetch: (url, options) => api.fetch(url, options),
    location,
    console,
    setTimeout: programmer(false),
    setInterval: programmer(true),
    clearTimeout: annuler,
    clearInterval: annuler,
    Blob,
    URL: URLFausse,
  });
  fenetre.window = fenetre;
  const contexte = vm.createContext(fenetre);
  vm.runInContext("Date.now = function () { return " + MAINTENANT + "; };", contexte);
  vm.runInContext(APP, contexte, { filename: "app.js" });
  return { doc, api, fenetre, minuteries, location, telechargements };
}

async function attendre() {
  for (let i = 0; i < 40; i++) await new Promise((r) => setImmediate(r));
}

async function ouvrirEtAttendre(reglages) {
  const p = ouvrir(reglages);
  await attendre();
  return p;
}

/* ---- Outils ---- */

function parId(p, id) {
  const e = p.doc.getElementById(id);
  assert.ok(e, "élément #" + id + " absent");
  return e;
}

function parCle(p, cle) {
  return p.doc.trouver((n) => n.getAttribute("data-cle") === cle);
}

function exigerCle(p, cle) {
  const e = parCle(p, cle);
  assert.ok(e, "élément de clé « " + cle + " » absent");
  return e;
}

function requetes(p, methode, url) {
  return p.api.requetes.filter((r) => r.methode === methode && (url === undefined ||
    (url instanceof RegExp ? url.test(r.url) : r.url === url)));
}

function evenement(cible, type, init) {
  cible.dispatchEvent(new Evenement(type, init));
}

function choisir(select, valeur) {
  select.value = valeur;
  evenement(select, "change");
}

function saisir(champ, valeur) {
  champ.value = valeur;
  evenement(champ, "input");
}

/* Liens <a> créés par le script, marqués « clique » quand ils reçoivent un clic. */
function espionnerAncres(p) {
  const ancres = [];
  const creer = p.doc.createElement.bind(p.doc);
  p.doc.createElement = (nom) => {
    const e = creer(nom);
    if (e.tagName === "A") {
      ancres.push(e);
      e.addEventListener("click", () => { e.clique = true; });
    }
    return e;
  };
  return ancres;
}

function lancerMinuteries(p) {
  for (const m of p.minuteries.slice()) if (!m.repete) m.f();
}

function intervalle(p) {
  const m = p.minuteries.find((x) => x.repete);
  return m || null;
}

/* Le focus est sur e. Comparaison par identité, message lisible : assert.equal sur deux nœuds du
 * faux DOM afficherait tout le document. */
function exigerFocus(p, e, message) {
  const a = p.doc.activeElement;
  const decrire = (n) => !n ? "rien" : n.getAttribute("data-cle") ||
    (n.getAttribute("id") ? "#" + n.getAttribute("id")
      : n.tagName + " « " + n.textContent.replace(/s+/g, " ").trim().slice(0, 30) + " »");
  assert.ok(a === e, (message || "focus") + " : attendu sur " + decrire(e) + ", trouvé sur " + decrire(a));
}

function verifierAdresses(p) {
  for (const r of p.api.requetes) assert.match(r.url, ADRESSES_PERMISES, "adresse inattendue " + r.url);
}

/* ---- Tests ---- */

const TESTS = [];
function test(nom, f) { TESTS.push({ nom, f }); }

test("nouveautés : compteurs par catégorie depuis la dernière visite, puis POST /api/visite", async () => {
  let compteursAuMomentDeLaVisite = null;
  let page = null;
  const p = ouvrir({
    preparer: (api) => {
      api.surRequete = (req) => {
        if (req.url === "/api/visite") {
          compteursAuMomentDeLaVisite = page.doc.getElementById("nouveautes-liste").textContent;
        }
      };
    },
  });
  page = p;
  await attendre();
  const cours = exigerCle(p, "n-COURS");
  assert.match(cours.textContent, /Cours/);
  assert.match(cours.textContent, /3/);
  assert.match(exigerCle(p, "n-EXAMEN").textContent, /Examen.*2/);
  assert.match(exigerCle(p, "n-INCONNU").textContent, /Non class/);
  assert.ok(exigerCle(p, "n-CLUB").classList.contains("zero"));
  assert.ok(cours.classList.contains("categorie-cours"), "couleur de la catégorie");
  assert.ok(exigerCle(p, "n-INCONNU").classList.contains("categorie-inconnu"));
  assert.match(parId(p, "nouveautes-depuis").textContent, /hier à 18:20/);
  assert.match(parId(p, "nouveautes-depuis").textContent, /11\u00a0e-mails/);
  const visite = requetes(p, "POST", "/api/visite");
  assert.equal(visite.length, 1);
  assert.ok(compteursAuMomentDeLaVisite && /Cours/.test(compteursAuMomentDeLaVisite),
    "POST /api/visite envoyé avant l'affichage des compteurs");
  const iTableau = p.api.requetes.findIndex((r) => r.url === "/api/tableau");
  assert.ok(iTableau >= 0 && iTableau < p.api.requetes.indexOf(visite[0]));
});

test("nouveautés : après la visite, l'actualisation ajoute les arrivées aux compteurs de départ", async () => {
  const p = await ouvrirEtAttendre({ preparer: (api) => { api.nouveautesApresVisite = { COURS: 2, CLUB: 1 }; } });
  intervalle(p).f();
  await attendre();
  assert.match(exigerCle(p, "n-COURS").textContent, /5/);
  assert.match(exigerCle(p, "n-CLUB").textContent, /1/);
  assert.ok(!exigerCle(p, "n-CLUB").classList.contains("zero"));
  assert.match(parId(p, "nouveautes-depuis").textContent, /hier à 18:20.*14\u00a0e-mails/);
  assert.equal(requetes(p, "POST", "/api/visite").length, 1, "une seule visite par chargement");
});

for (const forme of ["2026-12-03T10:00:05.123+01:00", "2026-12-03T09:00:05Z", "2026-12-03T10:00:05+0100"]) {
  test("nouveautés : visite renvoyée sous la forme " + forme + ", relue sous une autre", async () => {
    const p = await ouvrirEtAttendre({
      preparer: (api) => {
        api.nouveautesApresVisite = { COURS: 2 };
        api.visiteRenvoyee = forme;
      },
    });
    intervalle(p).f();
    await attendre();
    assert.match(exigerCle(p, "n-COURS").textContent, /Cours5$/, "compteurs de départ gardés");
    assert.match(parId(p, "nouveautes-depuis").textContent, /hier à 18:20.*13\u00a0e-mails/);
  });
}

test("nouveautés : visite enregistrée par un autre onglet, les compteurs repartent de là", async () => {
  const p = await ouvrirEtAttendre({ preparer: (api) => { api.nouveautesApresVisite = { COURS: 2 }; } });
  p.api.tableau.derniere_visite = "2026-12-03T10:00:07+01:00";
  intervalle(p).f();
  await attendre();
  assert.match(exigerCle(p, "n-COURS").textContent, /Cours2$/);
  assert.match(parId(p, "nouveautes-depuis").textContent, /aujourd'hui à 10:00.*2\u00a0e-mails/);
});

test("nouveautés : première visite (derniere_visite nulle)", async () => {
  const p = await ouvrirEtAttendre({ preparer: (api) => { api.tableau.derniere_visite = null; } });
  assert.match(parId(p, "nouveautes-depuis").textContent, /Première visite/);
});

test("à faire : examen et devoir, priorité, date en français, lieu, bouton Supprimer", async () => {
  const p = await ouvrirEtAttendre();
  const examen = exigerCle(p, "e-12");
  const texte = examen.textContent;
  assert.match(texte, /Examen de traitement du signal/);
  assert.match(texte, /Demain/);
  assert.match(texte, /09:00 – 11:00/);
  assert.match(texte, /Priorité haute/);
  assert.match(texte, /Amphi A/);
  const devoir = exigerCle(p, "e-13");
  assert.match(devoir.textContent, /mar\. 8 déc\./);
  assert.match(devoir.textContent, /Toute la journée/);
  assert.match(devoir.textContent, /Priorité normale/);
  assert.equal(exigerCle(p, "e-12-supprimer").textContent, "Supprimer");
  assert.equal(p.api.tableau.a_faire[0].id, 12);
  const ordre = parId(p, "a-faire-liste").children.map((li) => li.getAttribute("data-cle"));
  assert.deepEqual(ordre, ["e-12", "e-13"]);
  assert.equal(parId(p, "a-faire-nombre").textContent, "2");
  assert.equal(parId(p, "titre-a-faire").textContent, "À faire (7 jours)");
});

test("à faire : Supprimer demande une confirmation, puis POST /api/evenement/<id>/supprimer", async () => {
  const p = await ouvrirEtAttendre();
  const bouton = exigerCle(p, "e-12-supprimer");
  bouton.click();
  await attendre();
  assert.equal(requetes(p, "POST", /evenement/).length, 0);
  assert.match(bouton.textContent, /Confirmer la suppression/);
  bouton.click();
  await attendre();
  const r = requetes(p, "POST", "/api/evenement/12/supprimer");
  assert.equal(r.length, 1);
  assert.equal(r[0].entetes["x-supmail-jeton"], JETON);
  assert.equal(r[0].entetes["content-type"], "application/json");
  assert.equal(parCle(p, "e-12"), null);
  assert.match(parId(p, "annonce").textContent, /Événement supprimé/);
  assert.equal(p.doc.activeElement.getAttribute("data-cle"), "e-13-titre");
});

test("à faire : Supprimer se désarme quand le bouton perd le focus", async () => {
  const p = await ouvrirEtAttendre();
  const bouton = exigerCle(p, "e-12-supprimer");
  bouton.click();
  exigerCle(p, "e-13-titre").focus();
  assert.equal(bouton.textContent, "Supprimer");
  bouton.click();
  await attendre();
  assert.equal(requetes(p, "POST", /evenement/).length, 0);
});

test("à vérifier : expéditeur, objet, catégorie, étiquettes, confiance, justification, actions", async () => {
  const p = await ouvrirEtAttendre();
  const ligne = exigerCle(p, "v-5");
  const t = ligne.textContent;
  assert.match(t, /Scolarité SUP'COM <scolarite@supcom\.tn>/);
  assert.match(t, /Convocation à l'examen de rattrapage/);
  assert.match(t, /Examen/);
  assert.match(t, /examen/);
  assert.match(t, /convocation/);
  assert.match(t, /Confiance 55\u00a0%/);
  assert.match(t, /mot-clé « examen » dans l'objet/);
  assert.match(t, /08:15/);
  assert.equal(exigerCle(p, "v-5-confirmer").textContent, "Confirmer");
  assert.equal(exigerCle(p, "v-5-ignorer").textContent, "Ignorer");
  const select = exigerCle(p, "v-5-categorie");
  assert.equal(select.tagName, "SELECT");
  const etiquette = p.doc.trouver((n) => n.tagName === "LABEL" && n.getAttribute("for") === select.id);
  assert.ok(etiquette && /catégorie/i.test(etiquette.textContent), "le select a une étiquette");
  const options = select.options;
  assert.equal(options[0].value, "");
  assert.equal(options.length, 11);
  assert.ok(options.find((o) => o.value === "EXAMEN").disabled, "catégorie actuelle non proposée");
  assert.ok(!options.some((o) => o.value === "INCONNU"));
  assert.equal(parId(p, "a-verifier-nombre").textContent, "2");
});

test("à vérifier : une correction de catégorie se fait en 2 clics (ouvrir, choisir)", async () => {
  const p = await ouvrirEtAttendre();
  const select = exigerCle(p, "v-5-categorie");
  evenement(select, "mousedown");                    /* clic 1 : ouvre la liste */
  select.focus();
  choisir(select, "COURS");                          /* clic 2 : choisit */
  await attendre();
  const r = requetes(p, "POST", "/api/email/5/categorie");
  assert.equal(r.length, 1);
  assert.deepEqual(JSON.parse(r[0].corps), { categorie: "COURS" });
  assert.equal(r[0].entetes["x-supmail-jeton"], JETON);
  assert.equal(r[0].entetes["content-type"], "application/json");
  assert.equal(parCle(p, "v-5"), null, "e-mail traité : il quitte le bloc");
  assert.match(parId(p, "annonce").textContent, /Classé en Cours/);
  assert.equal(parId(p, "annonce").getAttribute("aria-live"), "polite");
  assert.equal(parId(p, "a-verifier-nombre").textContent, "1");
  assert.equal(p.doc.activeElement.getAttribute("data-cle"), "v-6-objet", "focus sur la ligne suivante");
});

test("à vérifier : au clavier, une flèche ne corrige pas ; Entrée valide, Échap annule", async () => {
  const p = await ouvrirEtAttendre();
  const select = exigerCle(p, "v-5-categorie");
  select.focus();
  evenement(select, "keydown", { key: "ArrowDown" });
  choisir(select, "COURS");
  await attendre();
  assert.equal(requetes(p, "POST", /categorie/).length, 0, "la flèche seule n'envoie rien");
  evenement(select, "keydown", { key: "Escape" });
  assert.equal(select.value, "");
  evenement(select, "keydown", { key: "ArrowDown" });
  choisir(select, "DEVOIR");
  evenement(select, "keydown", { key: "Enter" });
  await attendre();
  const r = requetes(p, "POST", "/api/email/5/categorie");
  assert.equal(r.length, 1);
  assert.deepEqual(JSON.parse(r[0].corps), { categorie: "DEVOIR" });
});

test("à vérifier : un choix au clavier abandonné (perte du focus) n'envoie rien", async () => {
  const p = await ouvrirEtAttendre();
  const select = exigerCle(p, "v-5-categorie");
  select.focus();
  evenement(select, "keydown", { key: "ArrowUp" });
  choisir(select, "CLUB");
  exigerCle(p, "v-5-confirmer").focus();
  await attendre();
  assert.equal(select.value, "");
  assert.equal(requetes(p, "POST", /categorie/).length, 0);
});

test("à vérifier : Confirmer et Ignorer", async () => {
  const p = await ouvrirEtAttendre();
  exigerCle(p, "v-5-confirmer").click();
  await attendre();
  assert.equal(requetes(p, "POST", "/api/email/5/confirmer").length, 1);
  assert.match(parId(p, "annonce").textContent, /Confirmé/);
  exigerCle(p, "v-6-ignorer").click();
  await attendre();
  assert.equal(requetes(p, "POST", "/api/email/6/ignorer").length, 1);
  assert.match(parId(p, "annonce").textContent, /Ignoré/);
  assert.match(parId(p, "a-verifier-liste").textContent, /Rien à vérifier/);
  for (const r of requetes(p, "POST")) {
    assert.equal(r.entetes["x-supmail-jeton"], JETON);
    assert.equal(r.entetes["content-type"], "application/json");
    JSON.parse(r.corps);
  }
});

test("à vérifier : une action refusée par le serveur est annoncée et la ligne reste", async () => {
  const p = await ouvrirEtAttendre();
  p.api.panne = 500;
  p.api.panneUrl = /confirmer/;
  exigerCle(p, "v-5-confirmer").click();
  await attendre();
  assert.ok(parCle(p, "v-5"), "la ligne reste");
  assert.equal(exigerCle(p, "v-5-confirmer").disabled, false);
  assert.equal(exigerCle(p, "v-5-confirmer").getAttribute("aria-disabled"), null);
  assert.equal(p.doc.activeElement.getAttribute("data-cle"), "v-5-confirmer", "le focus reste sur le bouton");
  assert.match(parId(p, "annonce").textContent, /Base de données indisponible/);
});

test("quarantaine : raisons de l'alerte en français", async () => {
  const p = await ouvrirEtAttendre();
  const t = exigerCle(p, "q-7").textContent;
  assert.match(t, /Votre attestation/);
  assert.match(t, /Bombe de décompression : archive ZIP 1 200 pour 1/);
  assert.match(t, /Domaine sosie supc0m\.tn/);
  assert.match(t, /Élevée/);
  assert.match(t, /regle_future/);
  assert.equal(parCle(p, "q-7-confirmer"), null, "pas de libération depuis le bloc");
});

test("données hostiles : <img onerror>, balises et RLO restent du texte", async () => {
  const p = await ouvrirEtAttendre();
  const ligne = exigerCle(p, "v-6");
  assert.equal(exigerCle(p, "v-6-objet").textContent, "<img src=x onerror=alert(1)>");
  assert.match(ligne.textContent, /<b>gras<\/b>/);
  assert.match(ligne.textContent, /<script>alert\(1\)<\/script>/);
  assert.ok(!ligne.textContent.includes("\u202E"), "caractère RLO affiché tel quel");
  assert.match(ligne.textContent, /\[U\+202E\]fdp\.exe/);
  assert.match(ligne.textContent, /Non classé/);
  for (const balise of ["IMG", "SCRIPT", "IFRAME", "OBJECT", "EMBED", "STYLE", "LINK", "A"]) {
    assert.ok(!p.doc.creations.includes(balise), "élément " + balise + " créé");
  }
  assert.equal(p.doc.getElementsByTagName("img").length, 0);
  assert.equal(p.doc.getElementsByTagName("script").length, 1, "seul le script de la page");
});

test("identifiants : seuls des nombres entiers positifs entrent dans les adresses", async () => {
  const p = await ouvrirEtAttendre({
    preparer: (api) => {
      api.tableau.a_verifier.push(courriel("5/../../visite", { statut: "a_verifier" }));
      api.tableau.a_verifier.push(courriel(-3, { statut: "a_verifier" }));
      api.tableau.a_verifier.push(courriel(1e21, { statut: "a_verifier" }));
      api.tableau.a_faire.push({ id: "12/x", email_id: "?", titre: "Piège", debut: "2026-12-05T09:00:00+01:00",
        type: "examen", priorite: "basse", journee: false, annule: false });
    },
  });
  assert.match(parId(p, "a-verifier-liste").textContent, /Objet 5\/\.\.\/\.\.\/visite/);
  for (const b of p.doc.getElementsByTagName("button")) {
    if (!b.disabled && b.getAttribute("id") !== "actualiser") {
      b.click();
      b.click();
    }
  }
  await attendre();
  verifierAdresses(p);
});

test("chaque requête porte le jeton de la page", async () => {
  const p = await ouvrirEtAttendre();
  exigerCle(p, "v-5-objet").click();
  await attendre();
  assert.ok(p.api.requetes.length >= 4);
  for (const r of p.api.requetes) assert.equal(r.entetes["x-supmail-jeton"], JETON, r.url);
  verifierAdresses(p);
});

test("détail : extrait, pièces avec verdict, alertes, événements ; Échap le ferme", async () => {
  const p = await ouvrirEtAttendre();
  const objet = exigerCle(p, "v-5-objet");
  objet.click();
  await attendre();
  assert.equal(requetes(p, "GET", "/api/email/5").length, 1);
  const panneau = parId(p, "detail");
  assert.equal(panneau.hidden, false);
  assert.equal(parId(p, "detail-titre").textContent, "Convocation à l'examen de rattrapage");
  const t = parId(p, "detail-contenu").textContent;
  assert.match(t, /Vous êtes convoqué\(e\) à l'examen de rattrapage/);
  assert.match(t, /\[TEL_1\]/);
  assert.match(t, /convocation\.pdf/);
  assert.match(t, /47,1\u00a0Kio/);
  assert.match(t, /Saine/);
  assert.match(t, /devoir\.pdf\.exe/);
  assert.match(t, /Bloquée/);
  assert.match(t, /double extension \.pdf\.exe/);
  assert.match(t, /Texte caché/);
  assert.match(t, /Examen de traitement du signal/);
  assert.equal(p.doc.activeElement.getAttribute("id"), "detail-titre");
  evenement(p.doc.activeElement, "keydown", { key: "Escape" });
  assert.equal(panneau.hidden, true);
  assert.equal(p.doc.activeElement, objet, "le focus revient à l'objet");
});

test("détail : correction en 2 clics et suppression d'un événement", async () => {
  const p = await ouvrirEtAttendre();
  exigerCle(p, "v-5-objet").click();
  await attendre();
  const select = exigerCle(p, "d-categorie");
  evenement(select, "mousedown");                    /* clic 1 : ouvre la liste (et la focalise) */
  select.focus();
  choisir(select, "ADMINISTRATION");
  await attendre();
  const r = requetes(p, "POST", "/api/email/5/categorie");
  assert.equal(r.length, 1);
  assert.deepEqual(JSON.parse(r[0].corps), { categorie: "ADMINISTRATION" });
  assert.match(parId(p, "detail-contenu").textContent, /Administration/);
  assert.equal(parCle(p, "v-5"), null);
  assert.equal(p.doc.activeElement.getAttribute("data-cle"), "d-categorie", "focus sur la liste redessinée");
  const supprimer = exigerCle(p, "d-evt-12-supprimer");
  supprimer.click();
  supprimer.click();
  await attendre();
  assert.equal(requetes(p, "POST", "/api/evenement/12/supprimer").length, 1);
  assert.equal(parCle(p, "e-12"), null);
  assert.match(parId(p, "detail-contenu").textContent, /Supprimé/);
  assert.equal(p.doc.activeElement.getAttribute("id"), "detail-titre", "focus gardé dans le panneau");
});

test("détail : e-mail introuvable (404)", async () => {
  const p = await ouvrirEtAttendre();
  exigerCle(p, "q-7-objet").click();
  await attendre();
  assert.match(parId(p, "detail-contenu").textContent, /E-mail introuvable/);
  parId(p, "detail-fermer").click();
  assert.equal(parId(p, "detail").hidden, true);
});

test("liste : filtres statut et catégorie, pagination", async () => {
  const p = await ouvrirEtAttendre({ hash: "#emails" });
  assert.equal(parId(p, "vue-emails").hidden, false);
  assert.equal(parId(p, "vue-tableau").hidden, true);
  assert.equal(parId(p, "lien-emails").getAttribute("aria-current"), "page");
  assert.equal(requetes(p, "GET", "/api/emails?page=1").length, 1);
  assert.match(parId(p, "page-etat").textContent, /Page 1 sur 2/);
  assert.match(parId(p, "emails-resume").textContent, /57\u00a0e-mails/);
  assert.equal(parId(p, "emails-liste").children.length, 50);
  assert.equal(parId(p, "page-precedente").disabled, true);
  parId(p, "page-suivante").click();
  await attendre();
  assert.equal(requetes(p, "GET", "/api/emails?page=2").length, 1);
  assert.equal(parId(p, "emails-liste").children.length, 7);
  assert.equal(parId(p, "page-suivante").disabled, true);
  choisir(parId(p, "filtre-statut"), "a_verifier");
  await attendre();
  assert.equal(requetes(p, "GET", "/api/emails?statut=a_verifier&page=1").length, 1);
  choisir(parId(p, "filtre-categorie"), "EXAMEN");
  await attendre();
  assert.equal(requetes(p, "GET", "/api/emails?statut=a_verifier&categorie=EXAMEN&page=1").length, 1);
  assert.match(parId(p, "emails-liste").textContent, /Message 6/);
  const options = parId(p, "filtre-categorie").options.map((o) => o.value);
  assert.deepEqual(options.slice(0, 3), ["", "COURS", "DEVOIR"]);
  verifierAdresses(p);
});

test("liste : chaque ligne montre aussi étiquettes, confiance et justification", async () => {
  const p = await ouvrirEtAttendre({
    hash: "#emails",
    preparer: (api) => {
      Object.assign(api.courriels[0], {
        etiquettes: ["examen", "convocation", "\u202Eexe.pdf", "a", "b", "sixième"],
        justification: "mot-clé « examen » dans l'objet\nsuite",
        confiance: 0.55,
      });
    },
  });
  const ligne = exigerCle(p, "l-101");
  const t = ligne.textContent;
  assert.match(t, /examen/);
  assert.match(t, /convocation/);
  assert.match(t, /\[U\+202E\]exe\.pdf/, "RLO rendu visible");
  assert.ok(!t.includes("\u202E"), "RLO jamais affiché tel quel");
  assert.doesNotMatch(t, /sixième/, "5 étiquettes au plus");
  assert.match(t, /Confiance 55\u00a0%/);
  assert.match(t, /mot-clé « examen » dans l'objet suite/, "justification sur une ligne");
  const j = p.doc.trouver((n) => ligne.contains(n) && n.getAttribute("class") === "justification");
  assert.ok(j && j.dir === "auto", "sens d'écriture de la justification");
  const sans = exigerCle(p, "l-102");
  assert.equal(p.doc.trouver((n) => sans.contains(n) && n.getAttribute("class") === "justification"), null);
});

test("liste : vide, erreur du serveur, retour au tableau par l'adresse", async () => {
  const p = await ouvrirEtAttendre({ hash: "#emails", preparer: (api) => { api.courriels = []; } });
  assert.match(parId(p, "emails-liste").textContent, /Aucun e-mail/);
  p.api.erreurListe = { statut: 400, erreur: "Statut inconnu." };
  choisir(parId(p, "filtre-statut"), "recu");
  await attendre();
  assert.match(parId(p, "emails-liste").textContent, /Statut inconnu\./);
  p.location.hash = "#tableau";
  evenement(p.fenetre, "hashchange");
  assert.equal(parId(p, "vue-tableau").hidden, false);
  assert.equal(parId(p, "lien-tableau").getAttribute("aria-current"), "page");
  assert.equal(parId(p, "lien-emails").getAttribute("aria-current"), null);
});

test("chargement : blocs marqués occupés tant que la réponse n'est pas arrivée", async () => {
  const p = ouvrir({ preparer: (api) => { api.retenir = true; } });
  await attendre();
  const liste = parId(p, "a-verifier-liste");
  assert.equal(liste.getAttribute("aria-busy"), "true");
  assert.match(parId(p, "contenu").textContent, /Chargement/);
  p.api.liberer();
  await attendre();
  assert.equal(liste.getAttribute("aria-busy"), null);
  assert.ok(parCle(p, "v-5"));
});

test("vide : messages d'état quand il n'y a rien", async () => {
  const p = await ouvrirEtAttendre({
    preparer: (api) => {
      api.tableau.a_faire = [];
      api.tableau.a_verifier = [];
      api.tableau.quarantaine = [];
      api.tableau.nouveautes = {};
    },
  });
  assert.match(parId(p, "a-faire-liste").textContent, /Aucun examen ni devoir/);
  assert.match(parId(p, "a-verifier-liste").textContent, /Rien à vérifier/);
  assert.match(parId(p, "quarantaine-liste").textContent, /Aucun e-mail en quarantaine/);
  assert.match(parId(p, "nouveautes-depuis").textContent, /aucun nouvel e-mail/);
});

test("serveur arrêté : bandeau, puis retour à la normale à l'actualisation suivante", async () => {
  const p = await ouvrirEtAttendre({ preparer: (api) => { api.panne = "reseau"; } });
  const bandeau = parId(p, "bandeau");
  assert.equal(bandeau.hidden, false);
  assert.match(bandeau.textContent, /ne répond pas/);
  assert.match(bandeau.textContent, /Réessayer/);
  assert.equal(requetes(p, "POST", "/api/visite").length, 0);
  p.api.panne = null;
  intervalle(p).f();
  await attendre();
  assert.equal(bandeau.hidden, true);
  assert.ok(parCle(p, "v-5"));
  assert.equal(requetes(p, "POST", "/api/visite").length, 1);
});

test("jeton refusé (403) : « rechargez la page », plus d'actualisation automatique", async () => {
  const p = await ouvrirEtAttendre({ jeton: "ancien" });
  const bandeau = parId(p, "bandeau");
  assert.equal(bandeau.hidden, false);
  assert.match(bandeau.textContent, /Rechargez la page/);
  assert.equal(intervalle(p), null, "actualisation arrêtée");
  const recharger = p.doc.trouver((n) => n.tagName === "BUTTON" && bandeau.contains(n));
  recharger.click();
  assert.equal(p.location.rechargements, 1);
});

test("jeton refusé pendant une action : même bandeau", async () => {
  const p = await ouvrirEtAttendre();
  p.api.panne = 403;
  exigerCle(p, "v-5-confirmer").click();
  await attendre();
  assert.match(parId(p, "bandeau").textContent, /Rechargez la page/);
  assert.equal(intervalle(p), null);
});

test("erreur 500 au chargement : message du serveur", async () => {
  const p = await ouvrirEtAttendre({ preparer: (api) => { api.panne = 500; api.panneUrl = /tableau/; } });
  assert.match(parId(p, "bandeau").textContent, /Base de données indisponible/);
});

test("actualisation toutes les 30 s, sans fermer un select ouvert ni perdre le focus", async () => {
  const p = await ouvrirEtAttendre();
  const tic = intervalle(p);
  assert.ok(tic);
  assert.equal(tic.ms, 30000);
  const select = exigerCle(p, "v-5-categorie");
  select.focus();
  const avant = requetes(p, "GET", "/api/tableau").length;
  tic.f();
  await attendre();
  assert.equal(requetes(p, "GET", "/api/tableau").length, avant, "pas d'actualisation, select ouvert");
  assert.ok(p.doc.contains(select));
  exigerCle(p, "v-5-confirmer").focus();
  p.api.tableau.a_verifier.push(courriel(8, { statut: "a_verifier", objet: "Nouveau", categorie: "COURS" }));
  tic.f();
  await attendre();
  assert.equal(requetes(p, "GET", "/api/tableau").length, avant + 1);
  assert.ok(parCle(p, "v-8"), "nouvelle ligne affichée");
  assert.equal(p.doc.activeElement.getAttribute("data-cle"), "v-5-confirmer", "focus conservé");
  assert.equal(parId(p, "a-verifier-nombre").textContent, "3");
});

test("une réponse qui arrive pendant qu'un select est ouvert n'est pas affichée", async () => {
  const p = await ouvrirEtAttendre();
  p.api.retenir = true;
  exigerCle(p, "v-5-confirmer").focus();
  intervalle(p).f();
  await attendre();
  const select = exigerCle(p, "v-5-categorie");
  select.focus();
  p.api.tableau.a_verifier = [];
  p.api.liberer();
  await attendre();
  assert.ok(p.doc.contains(select), "le select ouvert reste en place");
});

test("annonce : effacée après quelques secondes", async () => {
  const p = await ouvrirEtAttendre();
  exigerCle(p, "v-5-confirmer").click();
  await attendre();
  const annonce = parId(p, "annonce");
  assert.notEqual(annonce.textContent, "");
  const m = p.minuteries.filter((x) => !x.repete).pop();
  m.f();
  assert.equal(annonce.textContent, "");
});

test("le jeton vient de la balise meta, jamais d'ailleurs", async () => {
  const p = await ouvrirEtAttendre();
  assert.ok(p.api.requetes.every((r) => r.entetes["x-supmail-jeton"] === JETON));
  assert.equal(requetes(p, "POST", "/api/visite")[0].corps, "{}");
  assert.equal(VISITE_ENREGISTREE.length > 0, true);
});

test("nouveautés : page ouverte sur la liste, la visite attend l'affichage du tableau", async () => {
  const p = await ouvrirEtAttendre({ hash: "#emails" });
  assert.equal(requetes(p, "GET", "/api/tableau").length, 1);
  assert.equal(requetes(p, "POST", "/api/visite").length, 0, "compteurs pas encore vus");
  p.location.hash = "#tableau";
  evenement(p.fenetre, "hashchange");
  await attendre();
  assert.equal(requetes(p, "POST", "/api/visite").length, 1);
  assert.match(exigerCle(p, "n-COURS").textContent, /3/, "compteurs de départ gardés");
});

test("nouveautés : onglet en arrière-plan, la visite attend qu'il soit affiché", async () => {
  const p = await ouvrirEtAttendre({ cache: true });
  assert.equal(requetes(p, "POST", "/api/visite").length, 0);
  const avant = requetes(p, "GET", "/api/tableau").length;
  p.doc.hidden = false;
  evenement(p.doc, "visibilitychange");
  await attendre();
  assert.equal(requetes(p, "POST", "/api/visite").length, 1);
  assert.equal(requetes(p, "GET", "/api/tableau").length, avant + 1, "actualisé au retour sur l'onglet");
});

test("détail : un extrait aux fins de ligne CRLF reste lisible", async () => {
  const p = await ouvrirEtAttendre({ preparer: (api) => { api.extrait = "Ligne 1\r\nLigne 2\rLigne 3"; } });
  exigerCle(p, "v-5-objet").click();
  await attendre();
  const extrait = p.doc.trouver((n) => n.getAttribute("class") === "extrait");
  assert.equal(extrait.textContent, "Ligne 1\nLigne 2\nLigne 3");
});

test("liste : une correction faite depuis le détail met la ligne à jour", async () => {
  const p = await ouvrirEtAttendre({ hash: "#emails" });
  assert.match(exigerCle(p, "l-101").textContent, /Cours/);
  exigerCle(p, "l-101-objet").click();
  await attendre();
  const select = exigerCle(p, "d-categorie");
  evenement(select, "mousedown");
  choisir(select, "OPPORTUNITE");
  await attendre();
  assert.equal(requetes(p, "POST", "/api/email/101/categorie").length, 1);
  const ligne = exigerCle(p, "l-101");
  assert.match(ligne.textContent, /Opportunité/);
  assert.doesNotMatch(ligne.textContent, /Cours/);
});

test("dates illisibles ou impossibles : « Date inconnue », jamais une date décalée", async () => {
  const p = await ouvrirEtAttendre({
    preparer: (api) => {
      api.tableau.a_faire[0].debut = "2026-02-31T09:00:00+01:00";
      api.tableau.a_faire[1].debut = "<b>demain</b>";
      api.tableau.a_verifier[0].date = "2026-13-01T00:00:00Z";
    },
  });
  assert.match(exigerCle(p, "e-12").textContent, /Date inconnue/);
  assert.doesNotMatch(exigerCle(p, "e-12").textContent, /mars/);
  assert.match(exigerCle(p, "e-13").textContent, /Date inconnue/);
  assert.ok(exigerCle(p, "v-5"));
});

test("quarantaine : règles de la porte d'entrée en français", async () => {
  const p = await ouvrirEtAttendre({
    preparer: (api) => {
      api.tableau.quarantaine[0].alertes.push({ couche: "porte", regle: "taille_email", gravite: "moyenne",
        detail: "" });
    },
  });
  assert.match(exigerCle(p, "q-7").textContent, /E-mail trop gros/);
});

test("nouveautés : une correction déplace l'e-mail d'un compteur à l'autre, et le reste", async () => {
  const p = await ouvrirEtAttendre();
  const select = exigerCle(p, "v-5-categorie");
  evenement(select, "mousedown");
  choisir(select, "COURS");
  await attendre();
  assert.match(exigerCle(p, "n-EXAMEN").textContent, /Examen1$/);
  assert.match(exigerCle(p, "n-COURS").textContent, /Cours4$/);
  intervalle(p).f();
  await attendre();
  assert.match(exigerCle(p, "n-EXAMEN").textContent, /Examen1$/, "après l'actualisation");
  assert.match(exigerCle(p, "n-COURS").textContent, /Cours4$/);
});

test("nouveautés : correction faite avant l'enregistrement de la visite", async () => {
  const p = await ouvrirEtAttendre({ hash: "#emails" });
  exigerCle(p, "v-5-objet").click();                 /* ligne du tableau, vue masquée */
  await attendre();
  const select = exigerCle(p, "d-categorie");
  evenement(select, "mousedown");
  choisir(select, "COURS");
  await attendre();
  assert.equal(requetes(p, "POST", "/api/visite").length, 0);
  assert.match(exigerCle(p, "n-EXAMEN").textContent, /Examen1$/);
  assert.match(exigerCle(p, "n-COURS").textContent, /Cours4$/);
});

/* ---- Focus au clavier : une action ne renvoie jamais en haut de la page ---- */

test("focus : Confirmer au clavier, le focus passe à la ligne suivante du bloc", async () => {
  const p = await ouvrirEtAttendre();
  const ok = exigerCle(p, "v-5-confirmer");
  ok.focus();
  ok.click();                                        /* Entrée sur un bouton */
  await attendre();
  assert.equal(requetes(p, "POST", "/api/email/5/confirmer").length, 1);
  assert.equal(p.doc.activeElement.getAttribute("data-cle"), "v-6-objet");
});

test("focus : catégorie choisie au clavier sur la dernière ligne, le focus remonte d'une ligne", async () => {
  const p = await ouvrirEtAttendre();
  const select = exigerCle(p, "v-6-categorie");
  select.focus();
  evenement(select, "keydown", { key: "ArrowDown" });
  choisir(select, "COURS");
  evenement(select, "keydown", { key: "Enter" });
  await attendre();
  assert.equal(requetes(p, "POST", "/api/email/6/categorie").length, 1);
  assert.equal(p.doc.activeElement.getAttribute("data-cle"), "v-5-objet");
});

test("focus : pendant la requête, le contrôle garde le focus (aria-disabled) et ignore les clics", async () => {
  const p = await ouvrirEtAttendre();
  p.api.retenir = true;
  const ok = exigerCle(p, "v-5-confirmer");
  ok.focus();
  ok.click();
  await attendre();
  exigerFocus(p, ok, "focus gardé pendant la requête");
  for (const c of ["v-5-confirmer", "v-5-categorie", "v-5-ignorer"]) {
    assert.equal(exigerCle(p, c).getAttribute("aria-disabled"), "true", c);
  }
  ok.click();
  exigerCle(p, "v-5-ignorer").click();
  const select = exigerCle(p, "v-5-categorie");
  evenement(select, "mousedown");
  choisir(select, "COURS");
  assert.equal(select.value, "", "choix ignoré pendant la requête");
  select.focus();
  evenement(select, "keydown", { key: "ArrowDown" });
  choisir(select, "DEVOIR");
  evenement(select, "keydown", { key: "Enter" });
  await attendre();
  assert.equal(requetes(p, "POST", /\/api\/email\/5\//).length, 1, "une seule requête");
  ok.focus();
  p.api.liberer();
  await attendre();
  assert.equal(p.doc.activeElement.getAttribute("data-cle"), "v-6-objet");
});

test("focus : Confirmer dans le détail, le focus reste dans le panneau", async () => {
  const p = await ouvrirEtAttendre();
  exigerCle(p, "v-5-objet").click();
  await attendre();
  const ok = exigerCle(p, "d-confirmer");
  ok.focus();
  ok.click();
  await attendre();
  assert.equal(requetes(p, "POST", "/api/email/5/confirmer").length, 1);
  assert.equal(parCle(p, "d-confirmer"), null, "e-mail traité : plus de bouton Confirmer");
  assert.equal(p.doc.activeElement.getAttribute("id"), "detail-titre");
});

function ajouterCourriels(api, jusqua) {
  for (let i = api.courriels.length + 1; i <= jusqua; i++) {
    api.courriels.push(courriel(100 + i, { objet: "Message " + i, categorie: "COURS" }));
  }
}

test("focus : Suivante au clavier, le focus reste sur le bouton tant qu'il sert", async () => {
  const p = await ouvrirEtAttendre({ hash: "#emails", preparer: (api) => ajouterCourriels(api, 120) });
  assert.match(parId(p, "page-etat").textContent, /Page 1 sur 3/);
  const suivante = parId(p, "page-suivante");
  p.api.retenir = true;
  suivante.focus();
  suivante.click();
  await attendre();
  exigerFocus(p, suivante, "focus gardé pendant le chargement");
  assert.equal(suivante.getAttribute("aria-disabled"), "true");
  assert.equal(parId(p, "page-precedente").getAttribute("aria-disabled"), "true");
  suivante.click();
  parId(p, "page-precedente").click();
  p.api.liberer();
  await attendre();
  assert.equal(requetes(p, "GET", /^\/api\/emails/).length, 2, "un seul chargement de page");
  assert.match(parId(p, "page-etat").textContent, /Page 2 sur 3/);
  exigerFocus(p, suivante);
  assert.equal(suivante.getAttribute("aria-disabled"), null);
  assert.equal(parId(p, "page-precedente").disabled, false);
});

test("focus : dernière page atteinte au clavier, le focus passe à la première ligne", async () => {
  const p = await ouvrirEtAttendre({ hash: "#emails" });
  const suivante = parId(p, "page-suivante");
  suivante.focus();
  suivante.click();
  await attendre();
  assert.match(parId(p, "page-etat").textContent, /Page 2 sur 2/);
  assert.equal(suivante.disabled, true);
  assert.equal(p.doc.activeElement.getAttribute("data-cle"), "l-151-objet");
  const precedente = parId(p, "page-precedente");
  precedente.focus();
  precedente.click();
  await attendre();
  assert.match(parId(p, "page-etat").textContent, /Page 1 sur 2/);
  assert.equal(precedente.disabled, true);
  assert.equal(p.doc.activeElement.getAttribute("data-cle"), "l-101-objet");
});

test("focus : liste en erreur, le bouton de page garde le focus", async () => {
  const p = await ouvrirEtAttendre({ hash: "#emails" });
  p.api.erreurListe = { statut: 500, erreur: "Base de données indisponible." };
  const suivante = parId(p, "page-suivante");
  suivante.focus();
  suivante.click();
  await attendre();
  assert.match(parId(p, "emails-liste").textContent, /Base de données indisponible/);
  exigerFocus(p, suivante);
  assert.equal(suivante.getAttribute("aria-disabled"), null);
});

test("focus : Réessayer au clavier reste dans le bandeau, puis rend le focus au tableau", async () => {
  const p = await ouvrirEtAttendre({ preparer: (api) => { api.panne = "reseau"; } });
  const bandeau = parId(p, "bandeau");
  const boutonBandeau = () => p.doc.trouver((n) => n.tagName === "BUTTON" && bandeau.contains(n));
  boutonBandeau().focus();
  boutonBandeau().click();
  await attendre();
  assert.equal(bandeau.hidden, false, "toujours hors ligne");
  exigerFocus(p, boutonBandeau(), "focus sur le nouveau bouton Réessayer");
  p.api.panne = null;
  boutonBandeau().click();
  await attendre();
  assert.equal(bandeau.hidden, true);
  assert.equal(p.doc.activeElement.getAttribute("id"), "titre-tableau");
});

test("focus : Fermer le détail rend le focus à la ligne de la liste, même redessinée", async () => {
  const p = await ouvrirEtAttendre({ hash: "#emails" });
  exigerCle(p, "l-101-objet").click();
  await attendre();
  const select = exigerCle(p, "d-categorie");
  evenement(select, "mousedown");
  choisir(select, "OPPORTUNITE");
  await attendre();
  parId(p, "detail-fermer").click();
  assert.equal(parId(p, "detail").hidden, true);
  assert.equal(p.doc.activeElement.getAttribute("data-cle"), "l-101-objet");
});

/* ---- Actions en cours sur plusieurs lignes ---- */

test("actions : deux lignes en cours, la première réponse ne réactive pas la seconde", async () => {
  const p = await ouvrirEtAttendre();
  p.api.retenir = true;
  exigerCle(p, "v-5-confirmer").click();
  exigerCle(p, "v-6-ignorer").click();
  await attendre();
  assert.equal(requetes(p, "POST", /\/api\/email\//).length, 2);
  p.api.libererUne();
  await attendre();
  assert.equal(parCle(p, "v-5"), null, "première réponse appliquée");
  for (const c of ["v-6-confirmer", "v-6-categorie", "v-6-ignorer"]) {
    assert.equal(exigerCle(p, c).getAttribute("aria-disabled"), "true", c + " encore occupé");
  }
  exigerCle(p, "v-6-ignorer").click();
  exigerCle(p, "v-6-confirmer").click();
  await attendre();
  assert.equal(requetes(p, "POST", "/api/email/6/ignorer").length, 1, "pas de double POST");
  assert.equal(requetes(p, "POST", "/api/email/6/confirmer").length, 0);
  p.api.liberer();
  await attendre();
  assert.match(parId(p, "a-verifier-liste").textContent, /Rien à vérifier/);
});

/* ---- Calendrier ---- */

function ouvrirCalendrier(reglages) {
  return ouvrirEtAttendre(Object.assign({ hash: "#calendrier" }, reglages || {}));
}

async function ouvrirFiche(p, cleEvenement) {
  exigerCle(p, cleEvenement).click();
  await attendre();
}

test("calendrier : mois, événements colorés par type et nommés en texte, légende, aujourd'hui", async () => {
  const p = await ouvrirCalendrier();
  assert.equal(requetes(p, "GET", "/api/evenements?debut=2026-11-30&fin=2027-01-04").length, 1);
  assert.equal(requetes(p, "GET", /evenements/)[0].entetes["x-supmail-jeton"], JETON);
  assert.equal(parId(p, "cal-periode").textContent, "Décembre 2026");
  assert.equal(parId(p, "cal-mois").getAttribute("aria-pressed"), "true");
  assert.equal(parId(p, "cal-semaine").getAttribute("aria-pressed"), "false");
  const examen = exigerCle(p, "c-12-2026-12-04");
  assert.equal(examen.tagName, "BUTTON");
  assert.ok(examen.classList.contains("evt-examen"));
  assert.match(examen.textContent, /Examen/);
  assert.match(examen.textContent, /09:00/);
  assert.match(examen.textContent, /Examen de traitement du signal/);
  for (const [c, type, libelle] of [["c-13-2026-12-08", "devoir", /Devoir/], ["c-14-2026-12-10", "atelier", /Atelier/],
    ["c-17-2026-11-30", "autre", /Autre/]]) {
    assert.ok(exigerCle(p, c).classList.contains("evt-" + type), c);
    assert.match(exigerCle(p, c).textContent, libelle, c);
  }
  assert.ok(exigerCle(p, "c-17-2026-12-01"), "événement de deux jours : aussi le lendemain");
  assert.equal(parCle(p, "c-17-2026-12-02"), null, "fin exclue");
  const legende = parId(p, "cal-legende").textContent;
  for (const m of [/Examen/, /Devoir/, /Atelier/, /Autre/, /Annulé/, /Retenu/]) assert.match(legende, m);
  assert.equal(exigerCle(p, "j-2026-12-03").getAttribute("aria-current"), "date");
  assert.ok(exigerCle(p, "j-2026-11-30").classList.contains("hors-mois"));
  assert.ok(!exigerCle(p, "j-2026-12-31").classList.contains("hors-mois"));
  assert.ok(exigerCle(p, "j-2027-01-03"), "la grille finit un dimanche");
  assert.equal(parCle(p, "j-2027-01-04"), null);
  verifierAdresses(p);
});

test("calendrier : annulé et retenu visiblement distincts, avec leur état en texte", async () => {
  const p = await ouvrirCalendrier();
  const annule = exigerCle(p, "c-15-2026-12-15");
  assert.ok(annule.classList.contains("evt-annule"));
  assert.match(annule.textContent, /Annulé/);
  const retenu = exigerCle(p, "c-16-2026-12-03");
  assert.ok(retenu.classList.contains("evt-retenu"));
  assert.ok(!retenu.classList.contains("evt-annule"), "retenu : pas présenté comme annulé");
  assert.match(retenu.textContent, /Retenu/);
  assert.ok(!exigerCle(p, "c-12-2026-12-04").classList.contains("evt-annule"));
  await ouvrirFiche(p, "c-16-2026-12-03");
  assert.match(parId(p, "cal-fiche").textContent, /e-mail à vérifier/);
});

test("calendrier : titres et lieux hostiles restent du texte", async () => {
  const p = await ouvrirCalendrier();
  const c = exigerCle(p, "c-16-2026-12-03");
  assert.match(c.textContent, /<img src=x onerror=alert\(1\)>\[U\+202E\]fdp\.exe/);
  assert.ok(!c.textContent.includes("\u202E"));
  await ouvrirFiche(p, "c-16-2026-12-03");
  const fiche = parId(p, "cal-fiche").textContent;
  assert.match(fiche, /<b>Salle<\/b>/);
  assert.ok(!fiche.includes("\u202E"));
  exigerCle(p, "f-modifier").click();
  assert.equal(parId(p, "f-titre").value, "<img src=x onerror=alert(1)>[U+202E]fdp.exe");
  for (const balise of ["IMG", "SCRIPT", "IFRAME", "B"]) assert.ok(!p.doc.creations.includes(balise), balise);
});

test("calendrier : semaine, puis précédente, suivante, aujourd'hui et retour au mois", async () => {
  const p = await ouvrirCalendrier();
  const semaine = parId(p, "cal-semaine");
  semaine.focus();
  semaine.click();
  await attendre();
  exigerFocus(p, semaine, "le bouton garde le focus");
  assert.equal(requetes(p, "GET", "/api/evenements?debut=2026-11-30&fin=2026-12-07").length, 1);
  assert.equal(semaine.getAttribute("aria-pressed"), "true");
  assert.equal(parId(p, "cal-mois").getAttribute("aria-pressed"), "false");
  assert.equal(parId(p, "cal-periode").textContent, "Semaine du 30 nov. au 6 déc. 2026");
  const examen = exigerCle(p, "c-12-2026-12-04");
  assert.match(examen.textContent, /09:00 – 11:00/);
  assert.match(examen.textContent, /Amphi A/);
  assert.match(exigerCle(p, "c-17-2026-11-30").textContent, /Toute la journée/);
  assert.equal(parCle(p, "c-13-2026-12-08"), null, "hors de la semaine");
  assert.match(exigerCle(p, "j-2026-12-03").textContent, /jeu\. 3 déc\./);
  assert.match(exigerCle(p, "j-2026-12-05").textContent, /Rien de prévu/);
  const suivant = parId(p, "cal-suivant");
  suivant.focus();
  suivant.click();
  await attendre();
  exigerFocus(p, suivant);
  assert.equal(requetes(p, "GET", "/api/evenements?debut=2026-12-07&fin=2026-12-14").length, 1);
  assert.ok(exigerCle(p, "c-13-2026-12-08"));
  parId(p, "cal-precedent").click();
  await attendre();
  parId(p, "cal-precedent").click();
  await attendre();
  assert.equal(requetes(p, "GET", "/api/evenements?debut=2026-11-23&fin=2026-11-30").length, 1);
  assert.equal(requetes(p, "GET", "/api/evenements?debut=2026-11-30&fin=2026-12-07").length, 2);
  parId(p, "cal-aujourdhui").click();
  await attendre();
  assert.equal(requetes(p, "GET", "/api/evenements?debut=2026-11-30&fin=2026-12-07").length, 3);
  parId(p, "cal-mois").click();
  await attendre();
  assert.equal(requetes(p, "GET", "/api/evenements?debut=2026-11-30&fin=2027-01-04").length, 2);
  parId(p, "cal-suivant").click();
  await attendre();
  assert.equal(requetes(p, "GET", "/api/evenements?debut=2026-12-28&fin=2027-02-01").length, 1);
  assert.equal(parId(p, "cal-periode").textContent, "Janvier 2027");
  verifierAdresses(p);
});

/* ---- Semaine en grille horaire ---- */

async function ouvrirSemaine(reglages) {
  const p = await ouvrirCalendrier(reglages);
  parId(p, "cal-semaine").click();
  await attendre();
  return p;
}

function aClasses(e, ...cs) {
  return !!e && cs.every((c) => e.classList.contains(c));
}

/* Ancêtre le plus proche (ou e lui-même) qui porte la classe c. */
function ancetre(e, c) {
  for (let x = e; x && x.nodeType === 1; x = x.parentNode) if (x.classList.contains(c)) return x;
  return null;
}

/* Placement d'un événement dans la grille : rangées du groupe dans la journée (« gl-9 gh-8 » :
 * début au quart d'heure 9, soit 09:00, sur 8 quarts) et rangées de l'événement dans son groupe. */
function placement(p, cleEvt) {
  const b = exigerCle(p, cleEvt);
  const groupe = b.parentNode;
  assert.ok(aClasses(groupe, "cal-groupe"), cleEvt + " : dans un groupe");
  assert.ok(aClasses(groupe.parentNode, "cal-plage"), cleEvt + " : dans la plage horaire");
  const rangees = (e) => (e.getAttribute("class") || "").split(/\s+/).filter((c) => /^g[lh]-/.test(c)).join(" ");
  return { groupe, dans: rangees(groupe), evt: rangees(b) };
}

function evt(id, titre, debut, fin, champs) {
  return Object.assign({ id, email_id: null, titre, debut, fin, journee: false, lieu: null, type: "autre",
    priorite: "basse", source: "ics", annule: false, retenu: false }, champs || {});
}

test("calendrier : semaine en grille horaire, 07:00 à 20:00, journée entière en haut", async () => {
  const p = await ouvrirSemaine();
  const heures = p.doc.trouver((n) => aClasses(n, "cal-heures"));
  assert.ok(heures, "colonne des heures");
  assert.equal(heures.getAttribute("aria-hidden"), "true", "les heures sont dans chaque bouton");
  const libelles = heures.children.map((h) => h.textContent);
  assert.deepEqual(libelles, ["07:00", "08:00", "09:00", "10:00", "11:00", "12:00", "13:00", "14:00", "15:00",
    "16:00", "17:00", "18:00", "19:00"]);
  assert.ok(aClasses(heures.children[2], "gl-9", "gh-4"), "09:00 sur la rangée de 09:00");
  /* Examen du vendredi, 09:00 – 11:00 : début et durée. */
  const examen = placement(p, "c-12-2026-12-04");
  assert.equal(examen.dans, "gl-9 gh-8");
  assert.equal(examen.evt, "gl-1 gh-8");
  assert.ok(exigerCle(p, "j-2026-12-04").contains(examen.groupe), "dans la colonne du vendredi");
  assert.ok(aClasses(exigerCle(p, "c-12-2026-12-04"), "evt", "evt-examen"), "couleur du type");
  assert.equal(placement(p, "c-16-2026-12-03").dans, "gl-29 gh-4", "retenu : 14:00 – 15:00");
  /* Journée entière : dans le bandeau du haut de chaque jour couvert, jamais dans la plage horaire. */
  for (const c of ["c-17-2026-11-30", "c-17-2026-12-01"]) {
    const b = exigerCle(p, c);
    assert.ok(ancetre(b, "cal-journee"), c + " : bandeau journée entière");
    assert.equal(ancetre(b, "cal-plage"), null, c);
    assert.match(b.textContent, /Toute la journée/);
  }
  /* Chaque jour : titre, puis bandeau, puis plage horaire (ordre de lecture et de tabulation). */
  assert.equal(exigerCle(p, "j-2026-12-03").getAttribute("aria-current"), "date");
  const samedi = exigerCle(p, "j-2026-12-05");
  assert.ok(samedi.children.some((n) => aClasses(n, "cal-plage")), "grille horaire même un jour sans événement");
  assert.match(samedi.textContent, /Rien de prévu/);
  /* Retour au mois : plus de grille horaire. */
  parId(p, "cal-mois").click();
  await attendre();
  assert.equal(p.doc.trouver((n) => aClasses(n, "cal-heures")), null);
  verifierAdresses(p);
});

test("calendrier : semaine, événements qui se chevauchent côte à côte, ordre des heures au clavier", async () => {
  const p = await ouvrirSemaine({ preparer: (api) => {
    api.evenements = [
      evt(41, "Cours A", "2026-12-02T08:00:00+01:00", "2026-12-02T10:00:00+01:00"),
      evt(42, "Réunion B", "2026-12-02T09:00:00+01:00", "2026-12-02T09:30:00+01:00", { type: "atelier" }),
      evt(43, "TP C", "2026-12-02T09:30:00+01:00", "2026-12-02T11:00:00+01:00", { type: "devoir" }),
      evt(44, "Club D", "2026-12-02T13:00:00+01:00", "2026-12-02T14:00:00+01:00"),
      evt(45, "Tôt", "2026-12-02T06:00:00+01:00", "2026-12-02T06:30:00+01:00"),
      evt(46, "Tard", "2026-12-02T21:00:00+01:00", null),
      evt(47, "Court", "2026-12-02T15:00:00+01:00", "2026-12-02T15:05:00+01:00"),
      evt(48, "Nuit", "2026-12-05T18:00:00+01:00", "2026-12-06T09:00:00+01:00", { type: "examen" }),
      evt(49, "Portes ouvertes", "2026-12-02T00:00:00+01:00", null, { journee: true }),
      evt(50, "Sans fin", "2026-12-03T16:00:00+01:00", null),
    ];
  } });
  const a = placement(p, "c-41-2026-12-02"), b = placement(p, "c-42-2026-12-02"), c = placement(p, "c-43-2026-12-02");
  assert.ok(a.groupe === b.groupe && b.groupe === c.groupe, "A, B et C se chevauchent : un seul groupe");
  assert.equal(a.dans, "gl-5 gh-12", "groupe de 08:00 à 11:00");
  assert.deepEqual([a.evt, b.evt, c.evt], ["gl-1 gh-8", "gl-5 gh-2", "gl-7 gh-6"]);
  assert.deepEqual(a.groupe.children.map((n) => n.getAttribute("data-cle")),
    ["c-41-2026-12-02", "c-42-2026-12-02", "c-43-2026-12-02"], "par heure de début");
  const d = placement(p, "c-44-2026-12-02");
  assert.ok(d.groupe !== a.groupe, "D ne chevauche rien : son propre groupe, toute la largeur");
  assert.equal(d.dans, "gl-25 gh-4");
  assert.equal(placement(p, "c-45-2026-12-02").dans, "gl-1 gh-2", "avant 07:00 : en haut de la grille");
  assert.equal(placement(p, "c-46-2026-12-02").dans, "gl-51 gh-2", "après 20:00 : en bas de la grille");
  assert.match(exigerCle(p, "c-46-2026-12-02").textContent, /21:00/, "avec sa vraie heure");
  assert.equal(placement(p, "c-47-2026-12-02").dans, "gl-33 gh-2", "5 minutes : au moins une demi-heure");
  assert.equal(placement(p, "c-50-2026-12-03").dans, "gl-37 gh-4", "sans fin : une heure");
  assert.equal(placement(p, "c-48-2026-12-05").dans, "gl-45 gh-8", "samedi 18:00 jusqu'au bas");
  assert.equal(placement(p, "c-48-2026-12-06").dans, "gl-1 gh-8", "dimanche jusqu'à 09:00");
  /* Ordre du document = ordre de tabulation et de lecture : journée entière, puis par heure. */
  const ordre = p.doc.tous((n) => n.tagName === "BUTTON" && exigerCle(p, "j-2026-12-02").contains(n))
    .map((n) => n.getAttribute("data-cle").split("-")[1]);
  assert.deepEqual(ordre, ["49", "45", "41", "42", "43", "44", "47", "46"]);
  /* Au clavier : la fiche s'ouvre, et le focus revient sur l'événement de la grille. */
  const reunion = exigerCle(p, "c-42-2026-12-02");
  reunion.focus();
  await ouvrirFiche(p, "c-42-2026-12-02");
  assert.equal(parId(p, "cal-fiche-titre").textContent, "Réunion B");
  exigerCle(p, "f-fermer").click();
  exigerFocus(p, exigerCle(p, "c-42-2026-12-02"), "retour à l'événement de la grille");
});

test("calendrier : semaine, 300 événements au même moment et dates hostiles, sans erreur", async () => {
  const p = await ouvrirSemaine({ preparer: (api) => {
    api.evenements = [];
    for (let i = 0; i < 300; i++) {
      api.evenements.push(evt(100 + i, "Réunion " + i, "2026-12-02T10:00:00+01:00", "2026-12-02T11:00:00+01:00"));
    }
    api.evenements.push(evt(400, "Fin avant le début", "2026-12-04T12:00:00+01:00", "2026-12-04T11:00:00+01:00"),
      evt(401, "Fin illisible", "2026-12-04T17:00:00+01:00", "demain"),
      evt(402, "Jusqu'en 2030", "2026-12-05T19:00:00+01:00", "2030-01-01T00:00:00+01:00"));
  } });
  const g = placement(p, "c-100-2026-12-02").groupe;
  assert.equal(g.children.length, 300, "un seul groupe, 300 boutons côte à côte");
  assert.ok(g.children.every((b) => aClasses(b, "gl-1", "gh-4")));
  assert.equal(placement(p, "c-400-2026-12-04").dans, "gl-21 gh-4", "fin avant le début : une heure");
  assert.equal(placement(p, "c-401-2026-12-04").dans, "gl-41 gh-4", "fin illisible : une heure");
  assert.equal(placement(p, "c-402-2026-12-05").dans, "gl-49 gh-4");
  assert.equal(placement(p, "c-402-2026-12-06").dans, "gl-1 gh-52", "le lendemain : toute la grille");
  verifierAdresses(p);
});

test("calendrier : chargement occupé, réponse périmée ignorée", async () => {
  const p = ouvrir({ hash: "#calendrier", preparer: (api) => { api.retenir = true; } });
  await attendre();
  assert.equal(parId(p, "cal-grille").getAttribute("aria-busy"), "true");
  parId(p, "cal-suivant").click();
  await attendre();
  p.api.liberer();                                   /* décembre répond avant janvier */
  await attendre();
  assert.equal(parId(p, "cal-grille").getAttribute("aria-busy"), null);
  assert.equal(parId(p, "cal-periode").textContent, "Janvier 2027");
  assert.equal(parCle(p, "c-12-2026-12-04"), null, "réponse de décembre arrivée trop tard");
});

test("calendrier : la fiche d'un événement mène à l'e-mail d'origine ; le focus revient", async () => {
  const p = await ouvrirCalendrier();
  await ouvrirFiche(p, "c-12-2026-12-04");
  const fiche = parId(p, "cal-fiche");
  assert.equal(fiche.hidden, false);
  assert.equal(parId(p, "cal-fiche-titre").textContent, "Examen de traitement du signal");
  exigerFocus(p, parId(p, "cal-fiche-titre"));
  const t = fiche.textContent;
  assert.match(t, /Vendredi 4 décembre/);
  assert.match(t, /09:00 – 11:00/);
  assert.match(t, /Priorité haute/);
  assert.match(t, /Amphi A/);
  assert.match(t, /invitation \(\.ics\)/);
  exigerCle(p, "f-email").click();
  await attendre();
  assert.equal(requetes(p, "GET", "/api/email/5").length, 1);
  assert.equal(parId(p, "detail").hidden, false);
  parId(p, "detail-fermer").click();
  exigerFocus(p, exigerCle(p, "f-email"), "retour au bouton de la fiche");
  exigerCle(p, "f-fermer").click();
  assert.equal(fiche.hidden, true);
  exigerFocus(p, exigerCle(p, "c-12-2026-12-04"), "retour à l'événement");
  await ouvrirFiche(p, "c-17-2026-11-30");
  assert.equal(parCle(p, "f-email"), null, "sans e-mail d'origine, pas de lien");
});

test("calendrier : modifier le titre et le lieu n'envoie que ces champs", async () => {
  const p = await ouvrirCalendrier();
  await ouvrirFiche(p, "c-12-2026-12-04");
  exigerCle(p, "f-modifier").click();
  exigerFocus(p, parId(p, "f-titre"));
  assert.equal(parId(p, "f-titre").value, "Examen de traitement du signal");
  assert.equal(parId(p, "f-titre").getAttribute("maxlength"), "160");
  assert.equal(parId(p, "f-date").value, "2026-12-04");
  assert.equal(parId(p, "f-heure").value, "09:00");
  assert.equal(parId(p, "f-date-fin").value, "");
  assert.equal(parId(p, "f-heure-fin").value, "11:00");
  assert.equal(parId(p, "f-journee").checked, false);
  assert.equal(parId(p, "f-lieu").value, "Amphi A");
  for (const id of ["f-titre", "f-date", "f-heure", "f-date-fin", "f-heure-fin", "f-journee", "f-lieu"]) {
    assert.ok(p.doc.trouver((n) => n.tagName === "LABEL" && n.getAttribute("for") === id), "étiquette de " + id);
  }
  saisir(parId(p, "f-titre"), "Examen de traitement du signal (rattrapage)");
  saisir(parId(p, "f-lieu"), "  ");
  parId(p, "f-enregistrer").click();
  await attendre();
  const r = requetes(p, "POST", "/api/evenement/12");
  assert.equal(r.length, 1);
  assert.deepEqual(JSON.parse(r[0].corps), { titre: "Examen de traitement du signal (rattrapage)", lieu: null });
  assert.equal(r[0].entetes["x-supmail-jeton"], JETON);
  assert.equal(r[0].entetes["content-type"], "application/json");
  assert.match(exigerCle(p, "c-12-2026-12-04").textContent, /rattrapage/);
  assert.equal(p.doc.getElementById("f-titre"), null, "formulaire refermé");
  assert.match(parId(p, "cal-fiche").textContent, /modifié par vous/);
  assert.match(parId(p, "annonce").textContent, /Événement modifié/);
  exigerFocus(p, exigerCle(p, "f-modifier"));
});

test("calendrier : changer la date et les heures, puis passer en journée entière", async () => {
  const p = await ouvrirCalendrier();
  await ouvrirFiche(p, "c-12-2026-12-04");
  exigerCle(p, "f-modifier").click();
  saisir(parId(p, "f-date"), "2026-12-11");
  saisir(parId(p, "f-heure"), "08:30");
  saisir(parId(p, "f-heure-fin"), "10:00");
  parId(p, "f-enregistrer").click();
  await attendre();
  let r = requetes(p, "POST", "/api/evenement/12");
  assert.deepEqual(JSON.parse(r[0].corps),
    { debut: "2026-12-11T08:30:00+01:00", fin: "2026-12-11T10:00:00+01:00", journee: false });
  assert.equal(parCle(p, "c-12-2026-12-04"), null);
  assert.ok(exigerCle(p, "c-12-2026-12-11"));
  exigerCle(p, "f-modifier").click();
  parId(p, "f-journee").click();
  assert.ok(!parId(p, "f-heure").peutPrendreLeFocus(), "heures masquées en journée entière");
  saisir(parId(p, "f-date-fin"), "2026-12-12");
  parId(p, "f-enregistrer").click();
  await attendre();
  r = requetes(p, "POST", "/api/evenement/12");
  assert.deepEqual(JSON.parse(r[1].corps),
    { debut: "2026-12-11T00:00:00+01:00", fin: "2026-12-13T00:00:00+01:00", journee: true });
  assert.ok(exigerCle(p, "c-12-2026-12-12"), "deux jours, fin exclue");
  assert.match(parId(p, "cal-fiche").textContent, /toute la journée/i);
  exigerCle(p, "f-modifier").click();
  assert.equal(parId(p, "f-date-fin").value, "2026-12-12", "dernier jour, fin exclue retirée");
});

test("calendrier : contrôles avant envoi, message à côté du champ, focus sur le champ", async () => {
  const p = await ouvrirCalendrier();
  await ouvrirFiche(p, "c-12-2026-12-04");
  exigerCle(p, "f-modifier").click();
  const cas = [
    ["f-titre", "   ", /titre/i],
    ["f-titre", "x".repeat(161), /160/],
    ["f-titre", "a\u0007b", /caractère/i],
    ["f-lieu", "y".repeat(161), /160/],
    ["f-date", "2028-01-10", /un an/],
    ["f-date", "2026-02-31", /date/i],
    ["f-date", "", /date/i],
    ["f-heure", "25:00", /heure/i],
    ["f-heure-fin", "08:00", /après le début/],
    ["f-date-fin", "2026-12-01", /après le début/],
  ];
  for (const [id, valeur, message] of cas) {
    const champ = parId(p, id);
    const avant = champ.value;
    saisir(champ, valeur);
    parId(p, "f-enregistrer").click();
    await attendre();
    assert.equal(requetes(p, "POST", "/api/evenement/12").length, 0, id + " « " + valeur + " » : rien envoyé");
    assert.equal(champ.getAttribute("aria-invalid"), "true", id);
    assert.match(parId(p, id + "-erreur").textContent, message, id);
    assert.ok(champ.getAttribute("aria-describedby").split(" ").includes(id + "-erreur"), id);
    exigerFocus(p, champ, id);
    saisir(champ, avant);
  }
  parId(p, "f-enregistrer").click();
  await attendre();
  assert.equal(requetes(p, "POST", "/api/evenement/12").length, 0);
  assert.match(parId(p, "annonce").textContent, /Aucune modification/);
  assert.equal(p.doc.getElementById("f-titre"), null);
});

test("calendrier : un titre et un lieu de plus de 160 caractères (invitation .ics) n'empêchent pas de changer la date",
  async () => {
    const titre = "Atelier ".repeat(25).trim(), lieu = "Salle ".repeat(42).trim();
    const p = await ouvrirCalendrier({
      preparer: (api) => { Object.assign(api.evenements[0], { titre, lieu }); },
    });
    await ouvrirFiche(p, "c-12-2026-12-04");
    exigerCle(p, "f-modifier").click();
    saisir(parId(p, "f-date"), "2026-12-11");
    parId(p, "f-enregistrer").click();
    await attendre();
    const r = requetes(p, "POST", "/api/evenement/12");
    assert.equal(r.length, 1, "la date part seule");
    assert.deepEqual(JSON.parse(r[0].corps),
      { debut: "2026-12-11T09:00:00+01:00", fin: "2026-12-11T11:00:00+01:00", journee: false });
    assert.equal(p.doc.getElementById("f-titre"), null, "formulaire refermé");
    exigerCle(p, "f-modifier").click();
    saisir(parId(p, "f-titre"), titre + " bis");
    parId(p, "f-enregistrer").click();
    await attendre();
    assert.equal(requetes(p, "POST", "/api/evenement/12").length, 1, "un titre changé reste contrôlé");
    assert.match(parId(p, "f-titre-erreur").textContent, /160/);
  });

test("calendrier : l'erreur du serveur s'affiche à côté du champ désigné, ou du formulaire", async () => {
  const p = await ouvrirCalendrier({
    preparer: (api) => {
      api.erreurs["POST /api/evenement/12"] = [400, { erreur: "Date refusée par le serveur.", champ: "debut" }];
    },
  });
  await ouvrirFiche(p, "c-12-2026-12-04");
  exigerCle(p, "f-modifier").click();
  saisir(parId(p, "f-heure"), "10:00");
  const enregistrer = parId(p, "f-enregistrer");
  enregistrer.click();
  await attendre();
  assert.equal(requetes(p, "POST", "/api/evenement/12").length, 1);
  assert.match(parId(p, "f-date-erreur").textContent, /Date refusée par le serveur/);
  assert.equal(parId(p, "f-date").getAttribute("aria-invalid"), "true");
  exigerFocus(p, parId(p, "f-date"));
  assert.equal(enregistrer.getAttribute("aria-disabled"), null, "le bouton est rendu");
  p.api.erreurs["POST /api/evenement/12"] = [500, { erreur: "Base de données indisponible." }];
  enregistrer.click();
  await attendre();
  assert.match(parId(p, "f-erreur").textContent, /Base de données indisponible/);
  assert.equal(parId(p, "f-date").getAttribute("aria-invalid"), null);
  assert.ok(parId(p, "f-titre"), "le formulaire reste ouvert");
});

test("calendrier : Enregistrer pendant la requête n'envoie qu'une fois", async () => {
  const p = await ouvrirCalendrier();
  await ouvrirFiche(p, "c-14-2026-12-10");
  exigerCle(p, "f-modifier").click();
  saisir(parId(p, "f-titre"), "Atelier Git avancé");
  p.api.retenir = true;
  parId(p, "f-enregistrer").click();
  parId(p, "f-enregistrer").click();
  evenement(parId(p, "f-formulaire"), "submit");
  await attendre();
  p.api.liberer();
  await attendre();
  assert.equal(requetes(p, "POST", "/api/evenement/14").length, 1);
});

test("calendrier : la réponse d'une modification ne touche pas la fiche ouverte entre-temps", async () => {
  const p = await ouvrirCalendrier({
    preparer: (api) => { api.erreurs["POST /api/evenement/12"] = [400, { erreur: "Titre refusé.", champ: "titre" }]; },
  });
  await ouvrirFiche(p, "c-12-2026-12-04");
  exigerCle(p, "f-modifier").click();
  saisir(parId(p, "f-titre"), "Examen reporté");
  p.api.retenir = true;
  parId(p, "f-enregistrer").click();
  await attendre();
  await ouvrirFiche(p, "c-14-2026-12-10");
  exigerCle(p, "f-modifier").click();
  exigerFocus(p, parId(p, "f-titre"));
  p.api.liberer();
  await attendre();
  assert.equal(parId(p, "f-titre").value, "Atelier Git", "fiche de l'atelier");
  assert.equal(parId(p, "f-titre-erreur").textContent, "", "l'erreur de l'examen n'y est pas");
  assert.equal(parId(p, "f-titre").getAttribute("aria-invalid"), null);
  exigerFocus(p, parId(p, "f-titre"), "le focus reste dans la fiche ouverte");
});

test("calendrier : supprimer depuis la fiche, en deux temps ; l'événement apparaît annulé", async () => {
  const p = await ouvrirCalendrier();
  await ouvrirFiche(p, "c-14-2026-12-10");
  const b = exigerCle(p, "f-supprimer");
  b.click();
  await attendre();
  assert.equal(requetes(p, "POST", /supprimer/).length, 0);
  assert.match(b.textContent, /Confirmer la suppression/);
  b.click();
  await attendre();
  assert.equal(requetes(p, "POST", "/api/evenement/14/supprimer").length, 1);
  const c = exigerCle(p, "c-14-2026-12-10");
  assert.ok(c.classList.contains("evt-annule"));
  assert.match(c.textContent, /Annulé/);
  assert.equal(parCle(p, "f-supprimer"), null, "plus de suppression");
  assert.equal(parCle(p, "f-modifier"), null, "ni de modification");
  exigerFocus(p, parId(p, "cal-fiche-titre"));
  assert.match(parId(p, "annonce").textContent, /Événement supprimé/);
});

test("calendrier : Exporter (.ics) télécharge /api/calendrier.ics avec le jeton, par un Blob", async () => {
  const p = await ouvrirCalendrier();
  const ancres = espionnerAncres(p);
  p.api.retenir = true;
  const exporter = parId(p, "cal-exporter");
  assert.match(exporter.textContent, /Exporter \(\.ics\)/);
  exporter.click();
  exporter.click();
  await attendre();
  p.api.liberer();
  await attendre();
  const r = requetes(p, "GET", "/api/calendrier.ics");
  assert.equal(r.length, 1, "un seul téléchargement");
  assert.equal(r[0].entetes["x-supmail-jeton"], JETON);
  assert.equal(p.telechargements.objets.length, 1);
  assert.equal(await p.telechargements.objets[0].text(), ICS);
  assert.equal(ancres.length, 1);
  assert.equal(ancres[0].download, "supmail.ics");
  assert.equal(ancres[0].href, "blob:supmail/1");
  assert.ok(ancres[0].clique, "lien actionné");
  assert.ok(!p.doc.contains(ancres[0]), "lien retiré du document");
  assert.match(parId(p, "annonce").textContent, /supmail\.ics/);
  lancerMinuteries(p);
  assert.deepEqual(p.telechargements.revoques, ["blob:supmail/1"]);
  verifierAdresses(p);
});

test("calendrier : export refusé par le serveur, message et rien de téléchargé", async () => {
  const p = await ouvrirCalendrier({
    preparer: (api) => { api.erreurs["GET /api/calendrier.ics"] = [500, { erreur: "Base de données indisponible." }]; },
  });
  const exporter = parId(p, "cal-exporter");
  exporter.focus();
  exporter.click();
  await attendre();
  assert.equal(p.telechargements.objets.length, 0);
  assert.match(parId(p, "annonce").textContent, /Base de données indisponible/);
  exigerFocus(p, exporter);
  assert.equal(exporter.getAttribute("aria-disabled"), null);
  p.api.erreurs = {};
  p.api.panne = 403;
  exporter.click();
  await attendre();
  assert.match(parId(p, "bandeau").textContent, /Rechargez la page/);
});

test("calendrier : période refusée (400), serveur arrêté, puis retour à la normale", async () => {
  const p = await ouvrirCalendrier({
    preparer: (api) => { api.erreurs["GET /api/evenements"] = [400, { erreur: "Période de 62 jours au plus." }]; },
  });
  assert.match(parId(p, "cal-grille").textContent, /Période de 62 jours au plus/);
  p.api.erreurs = {};
  p.api.panne = "reseau";
  parId(p, "cal-suivant").click();
  await attendre();
  assert.match(parId(p, "bandeau").textContent, /ne répond pas/);
  p.api.panne = null;
  parId(p, "cal-precedent").click();
  await attendre();
  assert.ok(exigerCle(p, "c-12-2026-12-04"));
  assert.equal(parId(p, "bandeau").hidden, true);
});

test("calendrier : mois sans événement, message", async () => {
  const p = await ouvrirCalendrier({ preparer: (api) => { api.evenements = []; } });
  assert.match(parId(p, "cal-grille").textContent, /Aucun événement/);
});

/* ---- Tableau de bord : résumé du jour, règles proposées ---- */

test("tableau : « Résumé du jour », e-mails reçus par catégorie et échéances des 7 jours", async () => {
  const p = await ouvrirEtAttendre();
  const bloc = parId(p, "bloc-resume");
  assert.equal(bloc.hidden, false);
  assert.equal(parId(p, "titre-resume").textContent, "Résumé du jour");
  const t = bloc.textContent;
  assert.match(t, /Jeudi 3 décembre/);
  assert.match(t, /5\u00a0e-mails reçus/);
  assert.match(exigerCle(p, "r-COURS").textContent, /Cours.*2/);
  assert.match(exigerCle(p, "r-PUBLICITE").textContent, /Publicité.*2/);
  assert.equal(parCle(p, "r-CLUB"), null, "catégories sans e-mail omises");
  assert.match(t, /2\u00a0échéances/);
  const e = exigerCle(p, "re-12");
  assert.match(e.textContent, /Examen de traitement du signal/);
  assert.match(e.textContent, /Demain/);
  assert.match(e.textContent, /Examen/);
  exigerCle(p, "re-12-titre").click();
  await attendre();
  assert.equal(requetes(p, "GET", "/api/email/5").length, 1);
});

test("tableau : résumé vide, et serveur sans résumé (bloc masqué)", async () => {
  let p = await ouvrirEtAttendre({
    preparer: (api) => { api.tableau.resume = { jour: "2026-12-03", total: 0, nouveautes: {}, echeances: [] }; },
  });
  assert.match(parId(p, "bloc-resume").textContent, /Aucun e-mail reçu aujourd'hui/);
  assert.match(parId(p, "bloc-resume").textContent, /Aucune échéance/);
  p = await ouvrirEtAttendre({ preparer: (api) => { delete api.tableau.resume; } });
  assert.equal(parId(p, "bloc-resume").hidden, true);
});

test("tableau : règle proposée « expéditeur → catégorie », Activer puis Refuser", async () => {
  const p = await ouvrirEtAttendre();
  const zone = parId(p, "propositions");
  assert.equal(zone.hidden, false);
  const a = exigerCle(p, "p-31");
  assert.match(a.textContent, /Règle proposée : gdg\.supcom@gmail\.com → Club/);
  assert.match(a.textContent, /3\u00a0corrections/);
  const b = exigerCle(p, "p-32");
  assert.match(b.textContent, /<img src=x onerror=alert\(1\)>\[U\+202E\]@x\.tn → Publicité/);
  assert.ok(!b.textContent.includes("\u202E"));
  exigerCle(p, "p-31-activer").focus();
  exigerCle(p, "p-31-activer").click();
  await attendre();
  const r = requetes(p, "POST", "/api/regle/31/activer");
  assert.equal(r.length, 1);
  assert.equal(r[0].entetes["x-supmail-jeton"], JETON);
  assert.equal(parCle(p, "p-31"), null);
  assert.match(parId(p, "annonce").textContent, /Règle activée/);
  exigerFocus(p, exigerCle(p, "p-32-activer"), "focus sur la proposition suivante");
  exigerCle(p, "p-32-refuser").click();
  await attendre();
  assert.equal(requetes(p, "POST", "/api/regle/32/refuser").length, 1);
  assert.equal(zone.hidden, true);
  assert.match(parId(p, "annonce").textContent, /Règle refusée/);
  exigerFocus(p, parId(p, "titre-tableau"));
  intervalle(p).f();
  await attendre();
  assert.equal(zone.hidden, true, "ne revient pas à l'actualisation");
});

test("tableau : proposition en erreur, message et boutons rendus", async () => {
  const p = await ouvrirEtAttendre({
    preparer: (api) => { api.erreurs["POST /api/regle/31/activer"] = [404, { erreur: "Proposition introuvable." }]; },
  });
  exigerCle(p, "p-31-activer").click();
  await attendre();
  assert.match(parId(p, "annonce").textContent, /Proposition introuvable/);
  assert.ok(parCle(p, "p-31"));
  assert.equal(exigerCle(p, "p-31-activer").getAttribute("aria-disabled"), null);
});

/* ---- Réglages ---- */

test("vues : Calendrier et Réglages dans la navigation, chacune à son adresse", async () => {
  const p = await ouvrirEtAttendre();
  assert.equal(parId(p, "lien-calendrier").getAttribute("href"), "#calendrier");
  assert.equal(parId(p, "lien-reglages").getAttribute("href"), "#reglages");
  for (const [hash, vue, lien, titre] of [["#calendrier", "vue-calendrier", "lien-calendrier", /^Calendrier/],
    ["#reglages", "vue-reglages", "lien-reglages", /^Réglages/]]) {
    p.location.hash = hash;
    evenement(p.fenetre, "hashchange");
    await attendre();
    assert.equal(parId(p, vue).hidden, false, vue);
    for (const autre of ["vue-tableau", "vue-emails", "vue-calendrier", "vue-reglages"]) {
      if (autre !== vue) assert.equal(parId(p, autre).hidden, true, autre);
    }
    assert.equal(parId(p, lien).getAttribute("aria-current"), "page");
    assert.equal(parId(p, "lien-tableau").getAttribute("aria-current"), null);
    assert.match(p.doc.title, titre);
  }
});

function ouvrirReglages(reglages) {
  return ouvrirEtAttendre(Object.assign({ hash: "#reglages" }, reglages || {}));
}

const SEUILS = ["taille_email_max_mo", "taille_pj_max_mo", "nb_pj_max", "ratio_max", "debit_max"];

test("réglages : chemins, IA, cinq seuils avec leurs limites, note « prochain démarrage »", async () => {
  const p = await ouvrirReglages();
  assert.equal(requetes(p, "GET", "/api/reglages").length, 1);
  assert.equal(requetes(p, "GET", "/api/regles").length, 1);
  assert.equal(requetes(p, "GET", "/api/alertes?page=1").length, 1);
  assert.equal(parId(p, "r-dossier_depot").value, "C:\\SupMail\\depot");
  assert.equal(parId(p, "r-modele_gguf").value, "");
  assert.equal(parId(p, "r-ia_active").checked, true);
  assert.equal(parId(p, "r-taille_email_max_mo").value, "25");
  assert.equal(parId(p, "r-taille_email_max_mo").getAttribute("min"), "1");
  assert.equal(parId(p, "r-taille_email_max_mo").getAttribute("max"), "100");
  assert.match(parId(p, "r-taille_email_max_mo-aide").textContent, /entre 1 et 100/);
  assert.match(parId(p, "r-ratio_max-aide").textContent, /entre 10 et 400/);
  for (const cle of ["dossier_depot", "modele_gguf", "ia_active"].concat(SEUILS)) {
    assert.ok(p.doc.trouver((n) => n.tagName === "LABEL" && n.getAttribute("for") === "r-" + cle), "étiquette " + cle);
  }
  const note = parId(p, "r-dossier_depot-note");
  assert.equal(note.hidden, false);
  assert.match(note.textContent, /prendra effet au prochain démarrage/);
  assert.equal(parId(p, "r-modele_gguf-note").hidden, true);
  verifierAdresses(p);
});

test("réglages : limites et chemins vérifiés avant l'envoi ; seuls les réglages changés partent", async () => {
  const p = await ouvrirReglages();
  const email = parId(p, "r-taille_email_max_mo");
  const enregistrer = parId(p, "r-enregistrer");
  for (const v of ["101", "0", "2.5", "abc", "", "-3"]) {
    saisir(email, v);
    enregistrer.click();
    await attendre();
    assert.equal(requetes(p, "POST", "/api/reglages").length, 0, "« " + v + " » refusé");
    assert.match(parId(p, "r-taille_email_max_mo-erreur").textContent, /entre 1 et 100/, v);
    assert.equal(email.getAttribute("aria-invalid"), "true");
    exigerFocus(p, email);
  }
  saisir(email, "30");
  const modele = parId(p, "r-modele_gguf");
  for (const [v, m] of [["modeles/qwen.gguf", /absolu/], ["C:\\" + "a".repeat(260), /260/], ["C:\\a\u0001b", /caractère/]]) {
    saisir(modele, v);
    enregistrer.click();
    await attendre();
    assert.equal(requetes(p, "POST", "/api/reglages").length, 0, v);
    assert.match(parId(p, "r-modele_gguf-erreur").textContent, m, v);
    exigerFocus(p, modele);
  }
  saisir(modele, "D:\\IA\\qwen2.5-3b-instruct-q4_k_m.gguf");
  parId(p, "r-ia_active").click();
  enregistrer.click();
  await attendre();
  const r = requetes(p, "POST", "/api/reglages");
  assert.equal(r.length, 1);
  assert.deepEqual(JSON.parse(r[0].corps),
    { modele_gguf: "D:\\IA\\qwen2.5-3b-instruct-q4_k_m.gguf", ia_active: false, taille_email_max_mo: 30 });
  assert.equal(r[0].entetes["x-supmail-jeton"], JETON);
  assert.equal(email.getAttribute("aria-invalid"), null);
  assert.equal(parId(p, "r-taille_email_max_mo-erreur").textContent, "");
  assert.equal(parId(p, "r-modele_gguf-note").hidden, true, "le modèle n'attend pas de redémarrage");
  assert.match(parId(p, "annonce").textContent, /Réglages enregistrés/);
  enregistrer.click();
  await attendre();
  assert.equal(requetes(p, "POST", "/api/reglages").length, 1, "rien de changé, rien d'envoyé");
  assert.match(parId(p, "annonce").textContent, /Aucun changement/);
});

test("réglages : chemin vidé envoyé comme null ; erreur du serveur à côté du champ", async () => {
  const p = await ouvrirReglages({
    preparer: (api) => {
      api.erreurs["POST /api/reglages"] = [400, { erreur: "Seuil refusé par le serveur.", champ: "debit_max" }];
    },
  });
  saisir(parId(p, "r-debit_max"), "60");
  saisir(parId(p, "r-dossier_depot"), "");
  parId(p, "r-enregistrer").click();
  await attendre();
  assert.deepEqual(JSON.parse(requetes(p, "POST", "/api/reglages")[0].corps), { dossier_depot: null, debit_max: 60 });
  assert.match(parId(p, "r-debit_max-erreur").textContent, /Seuil refusé par le serveur/);
  exigerFocus(p, parId(p, "r-debit_max"));
  p.api.erreurs["POST /api/reglages"] = [500, { erreur: "Base de données indisponible." }];
  parId(p, "r-enregistrer").click();
  await attendre();
  assert.match(parId(p, "reglages-erreur").textContent, /Base de données indisponible/);
});

test("réglages : réglages indisponibles, le formulaire ne s'envoie pas", async () => {
  const p = await ouvrirReglages({ preparer: (api) => { api.erreurs["GET /api/reglages"] = [500, { erreur: "Panne." }]; } });
  assert.match(parId(p, "reglages-erreur").textContent, /Panne/);
  parId(p, "r-enregistrer").click();
  await attendre();
  assert.equal(requetes(p, "POST", "/api/reglages").length, 0);
});

test("réglages : « prochain démarrage » sans « Modifié » à l'ouverture ; « Modifié » reste après un autre envoi",
  async () => {
    const p = await ouvrirReglages();
    const note = parId(p, "r-dossier_depot-note");
    assert.equal(note.hidden, false, "le dossier de dépôt est lu au démarrage");
    assert.doesNotMatch(note.textContent, /Modifié/, "rien n'a changé");
    const enregistrer = parId(p, "r-enregistrer");
    saisir(parId(p, "r-dossier_depot"), "D:\\Courrier\\depot");
    enregistrer.click();
    await attendre();
    assert.match(note.textContent, /Modifié : prendra effet au prochain démarrage/);
    saisir(parId(p, "r-debit_max"), "60");
    enregistrer.click();
    await attendre();
    const r = requetes(p, "POST", "/api/reglages");
    assert.equal(r.length, 2);
    assert.deepEqual(JSON.parse(r[1].corps), { debit_max: 60 });
    assert.equal(note.hidden, false);
    assert.match(note.textContent, /Modifié/, "le redémarrage est toujours attendu");
    assert.equal(parId(p, "r-modele_gguf-note").hidden, true);
  });

test("réglages : tableau des règles (condition, valeur, catégorie, origine, utilisations, état)", async () => {
  const p = await ouvrirReglages();
  const r1 = exigerCle(p, "g-1").textContent;
  for (const m of [/Expéditeur/, /scolarite@supcom\.tn/, /Administration/, /Par défaut/, /12/]) assert.match(r1, m);
  assert.equal(exigerCle(p, "g-1-active").checked, true);
  const r3 = exigerCle(p, "g-3").textContent;
  assert.match(r3, /Mot-clé/);
  assert.match(r3, /<script>alert\(1\)<\/script>\[U\+202E\]/);
  assert.match(r3, /Manuelle/);
  assert.ok(!r3.includes("\u202E"));
  assert.equal(exigerCle(p, "g-3-active").checked, false);
  assert.ok(!p.doc.creations.includes("SCRIPT"));
});

test("réglages : ajouter une règle (contrôles, doublon 409, succès)", async () => {
  const p = await ouvrirReglages();
  const champ = parId(p, "nr-champ"), valeur = parId(p, "nr-valeur"), cat = parId(p, "nr-categorie");
  const ajouter = parId(p, "nr-ajouter");
  for (const [c, v, m] of [["mot_cle", "a", /2 à 64/], ["mot_cle", "x".repeat(65), /2 à 64/],
    ["expediteur", "pas une adresse", /adresse/], ["domaine", "supcom", /domaine/]]) {
    choisir(champ, c);
    saisir(valeur, v);
    choisir(cat, "CLUB");
    ajouter.click();
    await attendre();
    assert.equal(requetes(p, "POST", "/api/regles").length, 0, c + " « " + v + " »");
    assert.match(parId(p, "nr-valeur-erreur").textContent, m, v);
    exigerFocus(p, valeur);
  }
  choisir(champ, "domaine");
  saisir(valeur, "SUPCOM.tn");
  ajouter.click();
  await attendre();
  assert.equal(requetes(p, "POST", "/api/regles").length, 1);
  assert.match(parId(p, "nr-valeur-erreur").textContent, /existe déjà/);
  exigerFocus(p, valeur);
  saisir(valeur, "ieee.org");
  choisir(cat, "");
  ajouter.click();
  await attendre();
  assert.equal(requetes(p, "POST", "/api/regles").length, 1);
  assert.match(parId(p, "nr-categorie-erreur").textContent, /catégorie/i);
  choisir(cat, "CLUB");
  ajouter.click();
  await attendre();
  const r = requetes(p, "POST", "/api/regles");
  assert.equal(r.length, 2);
  assert.deepEqual(JSON.parse(r[1].corps), { champ: "domaine", valeur: "ieee.org", categorie: "CLUB" });
  assert.match(exigerCle(p, "g-40").textContent, /ieee\.org/);
  assert.match(exigerCle(p, "g-40").textContent, /Manuelle/);
  assert.equal(valeur.value, "", "formulaire vidé");
  assert.match(parId(p, "annonce").textContent, /Règle ajoutée/);
});

test("réglages : modifier, désactiver et supprimer une règle", async () => {
  const p = await ouvrirReglages();
  exigerCle(p, "g-2-modifier").click();
  const v = exigerCle(p, "g-2-valeur");
  exigerFocus(p, v);
  assert.equal(v.value, "supcom.tn");
  saisir(v, "supcom");
  exigerCle(p, "g-2-enregistrer").click();
  await attendre();
  assert.equal(requetes(p, "POST", "/api/regle/2").length, 0);
  assert.match(parId(p, "g-2-erreur").textContent, /domaine/);
  exigerFocus(p, exigerCle(p, "g-2-valeur"));
  saisir(exigerCle(p, "g-2-valeur"), "supcom.tn");
  choisir(exigerCle(p, "g-2-categorie"), "ADMINISTRATION");
  evenement(exigerCle(p, "g-2-valeur"), "keydown", { key: "Enter" });
  await attendre();
  assert.deepEqual(JSON.parse(requetes(p, "POST", "/api/regle/2")[0].corps), { categorie: "ADMINISTRATION" });
  assert.match(exigerCle(p, "g-2").textContent, /Administration/);
  assert.equal(parCle(p, "g-2-valeur"), null, "édition refermée");
  exigerFocus(p, exigerCle(p, "g-2-modifier"));
  exigerCle(p, "g-1-modifier").click();
  evenement(exigerCle(p, "g-1-valeur"), "keydown", { key: "Escape" });
  assert.equal(parCle(p, "g-1-valeur"), null, "Échap annule");
  exigerFocus(p, exigerCle(p, "g-1-modifier"));
  const active = exigerCle(p, "g-1-active");
  active.click();
  await attendre();
  assert.deepEqual(JSON.parse(requetes(p, "POST", "/api/regle/1")[0].corps), { active: false });
  assert.equal(exigerCle(p, "g-1-active").checked, false);
  exigerFocus(p, exigerCle(p, "g-1-active"));
  const s = exigerCle(p, "g-3-supprimer");
  s.click();
  await attendre();
  assert.equal(requetes(p, "POST", "/api/regle/3/supprimer").length, 0);
  s.click();
  await attendre();
  assert.equal(requetes(p, "POST", "/api/regle/3/supprimer").length, 1);
  assert.equal(parCle(p, "g-3"), null);
  assert.match(parId(p, "annonce").textContent, /Règle supprimée/);
});

test("réglages : activer une règle échoue, la case revient à son état", async () => {
  const p = await ouvrirReglages({ preparer: (api) => { api.erreurs["POST /api/regle/3"] = [500, { erreur: "Panne." }]; } });
  exigerCle(p, "g-3-active").click();
  await attendre();
  assert.equal(exigerCle(p, "g-3-active").checked, false);
  assert.match(parId(p, "annonce").textContent, /Panne/);
});

test("réglages : journal des alertes, 50 par page, lecture seule, lien vers l'e-mail", async () => {
  const p = await ouvrirReglages();
  const liste = parId(p, "alertes-liste");
  assert.equal(liste.children.length, 50);
  assert.match(parId(p, "alertes-page").textContent, /Page 1 sur 2/);
  assert.match(parId(p, "alertes-resume").textContent, /60\u00a0alertes/);
  const a = exigerCle(p, "a-999").textContent;
  assert.match(a, /Bombe de décompression : archive ZIP 1 pour 1/);
  assert.match(a, /Élevée/);
  assert.match(a, /Pièces jointes/);
  assert.match(a, /<img src=x onerror=alert\(1\)>\[U\+202E\]/);
  assert.ok(!a.includes("\u202E"));
  assert.match(exigerCle(p, "a-998").textContent, /regle_future/);
  assert.match(exigerCle(p, "a-995").textContent, /Trop d'e-mails en une minute/);
  assert.equal(parCle(p, "a-995-email"), null, "alerte sans e-mail : pas de lien");
  exigerCle(p, "a-999-email").click();
  await attendre();
  assert.equal(requetes(p, "GET", "/api/email/5").length, 1);
  parId(p, "detail-fermer").click();
  exigerFocus(p, exigerCle(p, "a-999-email"));
  assert.equal(parId(p, "alertes-precedente").disabled, true);
  parId(p, "alertes-suivante").click();
  await attendre();
  assert.equal(requetes(p, "GET", "/api/alertes?page=2").length, 1);
  assert.equal(liste.children.length, 10);
  assert.equal(parId(p, "alertes-suivante").disabled, true);
  assert.equal(requetes(p, "POST").length, 0, "lecture seule");
});

test("réglages : une règle en cours de modification garde la saisie quand le tableau se redessine", async () => {
  const p = await ouvrirReglages();
  exigerCle(p, "g-1-modifier").click();
  saisir(exigerCle(p, "g-1-valeur"), "examens@supcom.tn");
  choisir(exigerCle(p, "g-1-categorie"), "EXAMEN");
  exigerCle(p, "g-3-active").click();
  await attendre();
  assert.equal(requetes(p, "POST", "/api/regle/3").length, 1);
  assert.equal(exigerCle(p, "g-3-active").checked, true, "tableau redessiné");
  assert.equal(exigerCle(p, "g-1-valeur").value, "examens@supcom.tn");
  assert.equal(exigerCle(p, "g-1-categorie").value, "EXAMEN");
  exigerCle(p, "g-1-enregistrer").click();
  await attendre();
  assert.deepEqual(JSON.parse(requetes(p, "POST", "/api/regle/1")[0].corps),
    { valeur: "examens@supcom.tn", categorie: "EXAMEN" });
  exigerCle(p, "g-1-modifier").click();
  saisir(exigerCle(p, "g-1-valeur"), "autre@supcom.tn");
  evenement(exigerCle(p, "g-1-valeur"), "keydown", { key: "Escape" });
  exigerCle(p, "g-1-modifier").click();
  assert.equal(exigerCle(p, "g-1-valeur").value, "examens@supcom.tn", "Échap oublie la saisie");
});

test("réglages : le domaine de l'école garde sa catégorie vide ; SUSPECT n'est jamais proposé", async () => {
  const p = await ouvrirReglages();
  const valeurs = (s) => s.options.map((o) => o.value);
  const nouvelle = parId(p, "nr-categorie");
  assert.ok(!valeurs(nouvelle).includes("SUSPECT"));
  assert.ok(!valeurs(nouvelle).includes("aucune"), "expéditeur : une catégorie est exigée");
  assert.match(exigerCle(p, "g-2").textContent, /Aucune/);
  exigerCle(p, "g-2-modifier").click();
  const sel = exigerCle(p, "g-2-categorie");
  assert.equal(sel.value, "aucune");
  assert.ok(!valeurs(sel).includes("SUSPECT"));
  saisir(exigerCle(p, "g-2-valeur"), "supcom.rnu.tn");
  exigerCle(p, "g-2-enregistrer").click();
  await attendre();
  assert.deepEqual(JSON.parse(requetes(p, "POST", "/api/regle/2")[0].corps), { valeur: "supcom.rnu.tn" });
  assert.match(exigerCle(p, "g-2").textContent, /Aucune/);
  exigerCle(p, "g-1-modifier").click();
  assert.ok(!valeurs(exigerCle(p, "g-1-categorie")).includes("aucune"));
  assert.ok(!valeurs(exigerCle(p, "g-1-categorie")).includes("SUSPECT"));
  evenement(exigerCle(p, "g-1-valeur"), "keydown", { key: "Escape" });
  choisir(parId(p, "nr-champ"), "domaine");
  saisir(parId(p, "nr-valeur"), "ieee.org");
  choisir(nouvelle, "aucune");
  parId(p, "nr-ajouter").click();
  await attendre();
  assert.deepEqual(JSON.parse(requetes(p, "POST", "/api/regles")[0].corps),
    { champ: "domaine", valeur: "ieee.org", categorie: null });
  assert.match(exigerCle(p, "g-40").textContent, /Aucune/);
  choisir(parId(p, "nr-champ"), "expediteur");
  assert.ok(!valeurs(nouvelle).includes("aucune"));
  assert.equal(nouvelle.value, "");
});

test("réglages : valeurs de règle contrôlées comme le serveur ; une valeur inchangée n'est pas recontrôlée",
  async () => {
    const p = await ouvrirReglages({
      preparer: (api) => {
        api.regles.push({ id: 4, champ: "expediteur", valeur: "élève.délégué@supcom.tn", categorie: "CLUB",
          origine: "apprise", utilisations: 2, active: true });
      },
    });
    const champ = parId(p, "nr-champ"), valeur = parId(p, "nr-valeur"), ajouter = parId(p, "nr-ajouter");
    choisir(parId(p, "nr-categorie"), "EXAMEN");
    for (const [c, v, m] of [["expediteur", "a".repeat(65) + "@supcom.tn", /adresse/],
      ["expediteur", "x@" + "a".repeat(64) + ".tn", /adresse/], ["expediteur", "a b@supcom.tn", /adresse/],
      ["domaine", "a".repeat(64) + ".tn", /domaine/], ["domaine", "-supcom.tn", /domaine/],
      ["domaine", "supcom-.tn", /domaine/]]) {
      choisir(champ, c);
      saisir(valeur, v);
      ajouter.click();
      await attendre();
      assert.equal(requetes(p, "POST", "/api/regles").length, 0, c + " « " + v + " »");
      assert.match(parId(p, "nr-valeur-erreur").textContent, m, v);
    }
    const longue = "notifications-ne-pas-repondre@service-des-examens.etudiants.supcom.rnu.tn";
    choisir(champ, "expediteur");
    saisir(valeur, longue);
    choisir(parId(p, "nr-categorie"), "EXAMEN");
    ajouter.click();
    await attendre();
    assert.deepEqual(JSON.parse(requetes(p, "POST", "/api/regles")[0].corps),
      { champ: "expediteur", valeur: longue, categorie: "EXAMEN" });
    choisir(champ, "domaine");
    saisir(valeur, "a".repeat(63) + ".etudiants.supcom.rnu.tn");
    ajouter.click();
    await attendre();
    assert.equal(requetes(p, "POST", "/api/regles").length, 2, "étiquette de 63 caractères");
    exigerCle(p, "g-4-modifier").click();
    choisir(exigerCle(p, "g-4-categorie"), "ADMINISTRATION");
    exigerCle(p, "g-4-enregistrer").click();
    await attendre();
    assert.deepEqual(JSON.parse(requetes(p, "POST", "/api/regle/4")[0].corps), { categorie: "ADMINISTRATION" });
  });

test("identifiants (phase 5) : seuls des entiers positifs entrent dans les adresses", async () => {
  const p = await ouvrirEtAttendre({
    hash: "#calendrier",
    preparer: (api) => {
      api.evenements.push({ id: "12/../x", email_id: "5?x", titre: "Piège", debut: "2026-12-09T09:00:00+01:00",
        fin: null, journee: false, lieu: null, type: "examen", priorite: "basse", source: "ics", annule: false,
        retenu: false });
      api.regles.push({ id: -1, champ: "domaine", valeur: "piege.tn", categorie: "CLUB", origine: "manuelle",
        utilisations: 0, active: true });
      api.tableau.regles_proposees.push({ id: "31/../32", champ: "expediteur", valeur: "a@b.tn", categorie: "CLUB",
        corrections: 3 });
      api.alertes[0].email_id = "5/x";
    },
  });
  p.location.hash = "#reglages";
  evenement(p.fenetre, "hashchange");
  await attendre();
  assert.match(parId(p, "cal-grille").textContent, /Piège/);
  assert.match(parId(p, "regles-liste").textContent, /piege\.tn/);
  for (const b of p.doc.getElementsByTagName("button")) {
    if (!b.disabled && b.getAttribute("id") !== "actualiser") {
      b.click();
      b.click();
    }
  }
  await attendre();
  verifierAdresses(p);
});

/* ---- Lancement ---- */

(async () => {
  let echecs = 0;
  const filtre = process.argv[2] || "";            /* node tests/ui/test_app.js "focus" */
  for (const t of TESTS.filter((x) => x.nom.startsWith(filtre))) {
    try {
      await t.f();
      console.log("  ok    " + t.nom);
    } catch (e) {
      echecs++;
      console.log("  ÉCHEC " + t.nom);
      console.log(String(e && e.stack ? e.stack : e).split("\n").map((l) => "        " + l).join("\n"));
    }
  }
  const nombre = TESTS.filter((x) => x.nom.startsWith(filtre)).length;
  console.log(nombre + " tests de l'interface, " + echecs + " échec" + (echecs > 1 ? "s" : ""));
  process.exitCode = echecs ? 1 : 0;
})();
