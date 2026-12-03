"use strict";
(function () {
  var meta = document.querySelector('meta[name="jeton"]');
  var jeton = meta ? meta.getAttribute("content") : "";
  function api(methode, chemin, corps) {
    var options = { method: methode, headers: { "X-SupMail-Jeton": jeton } };
    if (corps !== undefined) {
      options.headers["Content-Type"] = "application/json";
      options.body = JSON.stringify(corps);
    }
    return fetch(chemin, options).then(function (reponse) {
      if (!reponse.ok) { throw new Error("HTTP " + reponse.status); }
      return reponse.json();
    });
  }
  window.supmail = { api: api };
})();
