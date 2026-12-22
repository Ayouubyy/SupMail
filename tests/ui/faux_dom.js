"use strict";
/*
 * faux_dom.js — DOM minimal pour exécuter src/web/static/app.js sous Node.js (make test-ui).
 *
 * Seules les API dont app.js a besoin existent. Les voies qui interprètent du HTML (innerHTML,
 * outerHTML, insertAdjacentHTML, document.write) lèvent une erreur : un test qui les
 * atteindrait échoue. lireHtml() construit le document à partir de src/web/static/index.html
 * (fichier bien formé écrit à la main : pas un analyseur HTML général).
 *
 * Focus : comme dans un navigateur (règle de « focus fixup » de HTML), l'élément qui a le focus
 * le perd, au profit de <body>, dès qu'il ne peut plus le prendre : contrôle désactivé, élément
 * (ou ancêtre) masqué par hidden, retiré du document. Il ne le retrouve pas ensuite. focus() sur
 * un élément qui ne peut pas le prendre ne fait rien.
 */

class Evenement {
  constructor(type, init) {
    const i = init || {};
    this.type = type;
    this.bubbles = i.bubbles !== false;
    this.key = i.key;
    this.altKey = !!i.altKey;
    this.ctrlKey = !!i.ctrlKey;
    this.metaKey = !!i.metaKey;
    this.shiftKey = !!i.shiftKey;
    this.target = null;
    this.currentTarget = null;
    this.defaultPrevented = false;
    this.arrete = false;
  }
  preventDefault() { this.defaultPrevented = true; }
  stopPropagation() { this.arrete = true; }
}

function interdit(nom) {
  return function () { throw new Error("faux DOM : " + nom + " est interdit"); };
}

class Noeud {
  constructor(doc) {
    this.ownerDocument = doc;
    this.parentNode = null;
    this.childNodes = [];
    this.ecouteurs = new Map();
  }
  get firstChild() { return this.childNodes[0] || null; }
  get lastChild() { return this.childNodes[this.childNodes.length - 1] || null; }
  get nextSibling() {
    if (!this.parentNode) return null;
    const freres = this.parentNode.childNodes;
    return freres[freres.indexOf(this) + 1] || null;
  }
  get previousSibling() {
    if (!this.parentNode) return null;
    const freres = this.parentNode.childNodes;
    return freres[freres.indexOf(this) - 1] || null;
  }
  get children() { return this.childNodes.filter((n) => n.nodeType === 1); }
  get firstElementChild() { return this.children[0] || null; }
  appendChild(n) { return this.insertBefore(n, null); }
  insertBefore(n, reference) {
    if (!(n instanceof Noeud)) throw new Error("faux DOM : appendChild attend un nœud");
    if (n.contains(this)) throw new Error("faux DOM : cycle");
    if (n.parentNode) n.parentNode.removeChild(n);
    const i = reference ? this.childNodes.indexOf(reference) : -1;
    if (reference && i < 0) throw new Error("faux DOM : référence absente");
    if (i < 0) this.childNodes.push(n);
    else this.childNodes.splice(i, 0, n);
    n.parentNode = this;
    return n;
  }
  removeChild(n) {
    const i = this.childNodes.indexOf(n);
    if (i < 0) throw new Error("faux DOM : removeChild d'un nœud absent");
    this.childNodes.splice(i, 1);
    n.parentNode = null;
    if (this.ownerDocument) this.ownerDocument.corrigerFocus();
    return n;
  }
  replaceChild(nouveau, ancien) {
    if (this.childNodes.indexOf(ancien) < 0) throw new Error("faux DOM : replaceChild d'un nœud absent");
    this.insertBefore(nouveau, ancien);
    return this.removeChild(ancien);
  }
  remove() { if (this.parentNode) this.parentNode.removeChild(this); }
  contains(n) {
    for (let x = n; x; x = x.parentNode) if (x === this) return true;
    return false;
  }
  get textContent() { return this.childNodes.map((c) => c.textContent).join(""); }
  set textContent(v) {
    for (const c of this.childNodes) c.parentNode = null;
    this.childNodes = [];
    const t = v === null || v === undefined ? "" : String(v);
    if (t !== "") this.appendChild(new Texte(this.ownerDocument, t));
    if (this.ownerDocument) this.ownerDocument.corrigerFocus();
  }
  addEventListener(type, f) {
    if (typeof f !== "function") throw new Error("faux DOM : écouteur qui n'est pas une fonction");
    if (!this.ecouteurs.has(type)) this.ecouteurs.set(type, []);
    this.ecouteurs.get(type).push(f);
  }
  removeEventListener(type, f) {
    const l = this.ecouteurs.get(type);
    if (l) this.ecouteurs.set(type, l.filter((g) => g !== f));
  }
  dispatchEvent(e) {
    e.target = e.target || this;
    const chemin = [];
    for (let x = this; x; x = x.parentNode) chemin.push(x);
    if (this.ownerDocument && this.ownerDocument.fenetre && chemin[chemin.length - 1] === this.ownerDocument) {
      chemin.push(this.ownerDocument.fenetre);
    }
    for (const n of e.bubbles ? chemin : [this]) {
      e.currentTarget = n;
      for (const f of (n.ecouteurs.get(e.type) || []).slice()) f.call(n, e);
      if (e.arrete) break;
    }
    return !e.defaultPrevented;
  }
}

class Texte extends Noeud {
  constructor(doc, data) {
    super(doc);
    this.nodeType = 3;
    this.data = data;
  }
  get textContent() { return this.data; }
  set textContent(v) { this.data = String(v); }
}

const BOOLEENS = { hidden: "hidden", disabled: "disabled" };
/* Contrôles qui prennent le focus sans tabindex, et qu'un attribut disabled en prive. */
const CONTROLES = ["BUTTON", "SELECT", "INPUT", "TEXTAREA"];
/* Attributs dont la modification peut retirer le focus. */
const ATTRIBUTS_FOCUS = ["disabled", "hidden", "tabindex", "href"];
const REFLETS = { id: "id", className: "class", type: "type", htmlFor: "for", dir: "dir", title: "title",
  href: "href", download: "download" };

class Element extends Noeud {
  constructor(doc, nom) {
    super(doc);
    this.nodeType = 1;
    this.tagName = nom.toUpperCase();
    this.attributs = new Map();
    this.valeurSaisie = "";
    this.choisi = false;
    for (const [prop, attr] of Object.entries(REFLETS)) {
      Object.defineProperty(this, prop, {
        get: () => (this.attributs.has(attr) ? this.attributs.get(attr) : ""),
        set: (v) => this.setAttribute(attr, String(v)),
      });
    }
    for (const [prop, attr] of Object.entries(BOOLEENS)) {
      Object.defineProperty(this, prop, {
        get: () => this.attributs.has(attr),
        set: (v) => (v ? this.setAttribute(attr, "") : this.removeAttribute(attr)),
      });
    }
  }
  setAttribute(nom, valeur) {
    const n = String(nom).toLowerCase();
    if (n.startsWith("on")) throw new Error("faux DOM : attribut " + n + " interdit");
    if (n === "style") throw new Error("faux DOM : attribut style interdit");
    this.attributs.set(n, String(valeur));
    if (ATTRIBUTS_FOCUS.includes(n)) this.ownerDocument.corrigerFocus();
  }
  getAttribute(nom) {
    const n = String(nom).toLowerCase();
    return this.attributs.has(n) ? this.attributs.get(n) : null;
  }
  hasAttribute(nom) { return this.attributs.has(String(nom).toLowerCase()); }
  removeAttribute(nom) {
    const n = String(nom).toLowerCase();
    this.attributs.delete(n);
    if (ATTRIBUTS_FOCUS.includes(n)) this.ownerDocument.corrigerFocus();
  }
  /* Peut prendre le focus : dans le document, focalisable (contrôle actif, lien, tabindex), sans
   * ancêtre masqué. */
  peutPrendreLeFocus() {
    const doc = this.ownerDocument;
    if (!doc.contains(this)) return false;
    const controle = CONTROLES.includes(this.tagName);
    if (controle && this.disabled) return false;
    if (!controle && !(this.tagName === "A" && this.hasAttribute("href")) && !this.hasAttribute("tabindex")) {
      return false;
    }
    for (let x = this; x && x !== doc; x = x.parentNode) if (x.hasAttribute("hidden")) return false;
    return true;
  }
  get classList() {
    const el = this;
    const lire = () => (el.getAttribute("class") || "").split(/\s+/).filter(Boolean);
    const ecrire = (l) => el.setAttribute("class", l.join(" "));
    return {
      contains: (c) => lire().includes(c),
      add: (...cs) => ecrire([...new Set([...lire(), ...cs])]),
      remove: (...cs) => ecrire(lire().filter((x) => !cs.includes(x))),
      toggle: (c, force) => {
        const present = lire().includes(c);
        const voulu = force === undefined ? !present : !!force;
        if (voulu && !present) ecrire([...lire(), c]);
        if (!voulu && present) ecrire(lire().filter((x) => x !== c));
        return voulu;
      },
    };
  }
  get tabIndex() {
    const t = this.getAttribute("tabindex");
    if (t !== null) return Number(t);
    return ["BUTTON", "SELECT", "INPUT", "A", "TEXTAREA"].includes(this.tagName) ? 0 : -1;
  }
  set tabIndex(v) { this.setAttribute("tabindex", String(v)); }
  get options() {
    const l = [];
    const parcourir = (n) => {
      for (const c of n.children) {
        if (c.tagName === "OPTION") l.push(c);
        else parcourir(c);
      }
    };
    parcourir(this);
    return l;
  }
  get value() {
    if (this.tagName === "SELECT") {
      const o = this.options;
      const choisie = o.find((x) => x.choisi) || o[0];
      return choisie ? choisie.value : "";
    }
    if (this.tagName === "OPTION") {
      return this.hasAttribute("value") ? this.getAttribute("value") : this.textContent;
    }
    return this.valeurSaisie;
  }
  set value(v) {
    if (this.tagName === "SELECT") {
      for (const o of this.options) o.choisi = o.value === String(v);
    } else if (this.tagName === "OPTION") {
      this.setAttribute("value", v);
    } else {
      this.valeurSaisie = String(v);
    }
  }
  get selected() { return this.choisi; }
  set selected(v) {
    if (v && this.parentNode) for (const o of this.parentNode.options || []) o.choisi = false;
    this.choisi = !!v;
  }
  get selectedIndex() { return this.options.findIndex((o) => o.choisi); }
  focus() {
    const doc = this.ownerDocument;
    if (!this.peutPrendreLeFocus()) return;
    const precedent = doc.activeElement;
    if (precedent === this) return;
    doc.actif = this;
    if (precedent && precedent !== doc.body) precedent.dispatchEvent(new Evenement("blur", { bubbles: false }));
    this.dispatchEvent(new Evenement("focus", { bubbles: false }));
  }
  blur() {
    const doc = this.ownerDocument;
    if (doc.activeElement !== this) return;
    doc.actif = null;
    this.dispatchEvent(new Evenement("blur", { bubbles: false }));
  }
  /* Case à cocher : état propre, initialisé par l'attribut checked. */
  get checked() { return this.coche === undefined ? this.hasAttribute("checked") : this.coche; }
  set checked(v) { this.coche = !!v; }
  /* Comme un navigateur : une case change d'état puis reçoit click et change ; un bouton
   * « submit » (type par défaut) envoie submit à son formulaire. */
  click() {
    if (this.disabled) return;
    this.focus();
    const type = (this.getAttribute("type") || "").toLowerCase();
    const caseACocher = this.tagName === "INPUT" && type === "checkbox";
    if (caseACocher) this.checked = !this.checked;
    const e = new Evenement("click");
    this.dispatchEvent(e);
    if (caseACocher) {
      if (e.defaultPrevented) this.checked = !this.checked;
      else this.dispatchEvent(new Evenement("change"));
      return;
    }
    if (e.defaultPrevented || this.tagName !== "BUTTON" || (type !== "" && type !== "submit")) return;
    let f = this.parentNode;
    while (f && f.tagName !== "FORM") f = f.parentNode;
    if (f) f.dispatchEvent(new Evenement("submit"));
  }
}

for (const nom of ["innerHTML", "outerHTML"]) {
  Object.defineProperty(Element.prototype, nom, { get: interdit(nom), set: interdit(nom) });
}
Element.prototype.insertAdjacentHTML = interdit("insertAdjacentHTML");

class Document extends Noeud {
  constructor() {
    super(null);
    this.ownerDocument = this;
    this.nodeType = 9;
    this.actif = null;
    this.hidden = false;
    this.fenetre = null;
    this.creations = [];          /* balises créées par le script, dans l'ordre */
  }
  get documentElement() { return this.children[0] || null; }
  get body() { return this.trouver((n) => n.tagName === "BODY"); }
  get activeElement() {
    if (this.actif && this.contains(this.actif)) return this.actif;
    return this.body;
  }
  /* Règle de « focus fixup » : l'élément qui ne peut plus avoir le focus le rend à <body>, sans
   * événement (Chromium : un bouton désactivé pendant qu'il a le focus). */
  corrigerFocus() {
    if (this.actif && !this.actif.peutPrendreLeFocus()) this.actif = null;
  }
  createElement(nom) {
    this.creations.push(String(nom).toUpperCase());
    return new Element(this, String(nom));
  }
  createTextNode(t) { return new Texte(this, String(t)); }
  trouver(predicat) {
    const pile = [...this.childNodes];
    while (pile.length) {
      const n = pile.shift();
      if (n.nodeType === 1 && predicat(n)) return n;
      pile.unshift(...n.childNodes);
    }
    return null;
  }
  tous(predicat) {
    const resultat = [];
    const parcourir = (n) => {
      for (const c of n.childNodes) {
        if (c.nodeType === 1) {
          if (predicat(c)) resultat.push(c);
          parcourir(c);
        }
      }
    };
    parcourir(this);
    return resultat;
  }
  getElementById(id) { return this.trouver((n) => n.getAttribute("id") === id); }
  getElementsByTagName(nom) {
    const t = String(nom).toUpperCase();
    return this.tous((n) => n.tagName === t);
  }
}
Document.prototype.write = interdit("document.write");
Document.prototype.writeln = interdit("document.writeln");

const VIDES = new Set(["meta", "link", "input", "br", "hr", "img", "source"]);
const ENTITES = { amp: "&", lt: "<", gt: ">", quot: "\"", apos: "'", nbsp: "\u00a0" };

function decoder(t) {
  return t.replace(/&(#x[0-9a-f]+|#[0-9]+|[a-z]+);/gi, (m, e) => {
    if (e[0] === "#") return String.fromCodePoint(e[1] === "x" || e[1] === "X" ? parseInt(e.slice(2), 16) : parseInt(e.slice(1), 10));
    return Object.prototype.hasOwnProperty.call(ENTITES, e) ? ENTITES[e] : m;
  });
}

/* Construit un Document à partir du texte d'index.html. */
function lireHtml(html) {
  const doc = new Document();
  let courant = doc;
  const re = /<!--[\s\S]*?-->|<!DOCTYPE[^>]*>|<(\/?)([a-zA-Z][a-zA-Z0-9-]*)((?:\s+[^\s=>/]+(?:\s*=\s*(?:"[^"]*"|'[^']*'|[^\s>]+))?)*)\s*(\/?)>|([^<]+)/gi;
  let m;
  while ((m = re.exec(html)) !== null) {
    if (m[5] !== undefined) {
      if (courant !== doc) courant.appendChild(new Texte(doc, decoder(m[5])));
      continue;
    }
    if (m[2] === undefined) continue;                      /* commentaire, doctype */
    const nom = m[2].toLowerCase();
    if (m[1] === "/") {
      if (courant.tagName !== nom.toUpperCase()) throw new Error("faux DOM : </" + nom + "> inattendue");
      courant = courant.parentNode;
      continue;
    }
    const e = new Element(doc, nom);
    const reAttr = /([^\s=>/]+)(?:\s*=\s*(?:"([^"]*)"|'([^']*)'|([^\s>]+)))?/g;
    let a;
    while ((a = reAttr.exec(m[3])) !== null) {
      const valeur = a[2] !== undefined ? a[2] : a[3] !== undefined ? a[3] : a[4] !== undefined ? a[4] : "";
      e.attributs.set(a[1].toLowerCase(), decoder(valeur));
    }
    courant.appendChild(e);
    if (nom === "option" && e.hasAttribute("selected")) e.choisi = true;
    if (!VIDES.has(nom) && m[4] !== "/") courant = e;
  }
  if (courant !== doc) throw new Error("faux DOM : balise <" + courant.tagName + "> jamais fermée");
  return doc;
}

/* Objet global du script (window) : reçoit les événements qui remontent du document. */
class Fenetre extends Noeud {
  constructor(doc) {
    super(doc);
    doc.fenetre = this;
  }
}

module.exports = { Evenement, Document, Element, Texte, Fenetre, lireHtml };
