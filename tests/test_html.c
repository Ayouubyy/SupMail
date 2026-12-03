/* test_html.c — HTML vers texte et extrait enregistré. */
#include "mini_test.h"
#include "mime/email.h"
#include "mime/html_texte.h"
#include "util/arene.h"

#include <string.h>

static void verifier_html(const char *html, const char *attendu)
{
    Arene *a = arene_creer(0);
    VERIFIER_EGAL_TEXTE(html_vers_texte(a, html, strlen(html)), attendu);
    arene_liberer(a);
}

static void test_html_base(void)
{
    verifier_html("<p>Bonjour</p><p>Salle B12</p>", "Bonjour\nSalle B12");
    verifier_html("<style>p{color:red}</style><p>A</p>", "A");
    verifier_html("<script>alert(1)</script>B", "B");
    verifier_html("<SCRIPT type=x>alert('<p>')</SCRIPT>B", "B");
    verifier_html("<!-- cache -->C", "C");
    verifier_html("a<br>b<br/>c", "a\nb\nc");
    verifier_html("<head><title>T</title></head><body>X</body>", "X");
    verifier_html("a   \n\n  b", "a b");
    verifier_html("<li>un<li>deux", "un\ndeux");
    /* Revue : une balise jamais fermée est du texte, la suite n'est pas perdue. */
    verifier_html("texte<p", "texte<p");
    verifier_html("<p>Salle B12</p>Rendez-vous <b et la suite", "Salle B12\nRendez-vous <b et la suite");
    verifier_html("a <x b <y c", "a <x b <y c");
    verifier_html("1 < 2 et 3 > 2", "1 < 2 et 3 > 2");
    verifier_html("", "");
}

static void test_html_entites(void)
{
    verifier_html("Caf&eacute; &amp; cr&egrave;me &#233;&#xE9;&nbsp;fin", "Caf\xC3\xA9 & cr\xC3\xA8me \xC3\xA9\xC3\xA9 fin");
    verifier_html("&zzz;", "&zzz;");
    verifier_html("&laquo;DS&raquo; &euro;5 l&rsquo;amphi", "\xC2\xAB" "DS" "\xC2\xBB \xE2\x82\xAC" "5 l\xE2\x80\x99" "amphi");
    verifier_html("&lt;b&gt; &quot;x&quot; &apos;y&apos;", "<b> \"x\" 'y'");
    verifier_html("&#0;&#x110000;", "\xEF\xBF\xBD\xEF\xBF\xBD");
}

/* Revue n°4 : HTML produit par Outlook (balises <o:p>, commentaires conditionnels, &nbsp;). */
static void test_html_outlook_mso(void)
{
    verifier_html(
        "<html><head><style>.x{}</style></head><body><!--[if mso]><v:shape/><![endif]-->"
        "<p class=MsoNormal>Salle&nbsp;&nbsp;B12<o:p></o:p></p>"
        "<p class=MsoNormal><o:p>&nbsp;</o:p></p><p>DS lundi</p></body></html>",
        "Salle B12\n\nDS lundi");
}

static void test_extrait(void)
{
    Arene *a = arene_creer(0);
    Email e;
    memset(&e, 0, sizeof e);

    char x[2001];
    memset(x, 'x', 2000);
    x[2000] = '\0';
    e.texte = x;
    VERIFIER_EGAL_ENTIER(strlen(extrait_construire(a, &e, EXTRAIT_POINTS_MAX)), 1500);

    char ete[4001];
    for (int i = 0; i < 2000; i++)
        memcpy(ete + 2 * i, "\xC3\xA9", 2);
    ete[4000] = '\0';
    e.texte = ete;
    VERIFIER_EGAL_ENTIER(strlen(extrait_construire(a, &e, EXTRAIT_POINTS_MAX)), 3000);

    e.texte = NULL;
    e.html = "<p>H</p>";
    VERIFIER_EGAL_TEXTE(extrait_construire(a, &e, EXTRAIT_POINTS_MAX), "H");
    e.texte = "  \r\n";
    VERIFIER_EGAL_TEXTE(extrait_construire(a, &e, EXTRAIT_POINTS_MAX), "H");
    e.texte = "\r\n  Bonjour  \r\n";
    VERIFIER_EGAL_TEXTE(extrait_construire(a, &e, EXTRAIT_POINTS_MAX), "Bonjour");
    e.texte = NULL;
    e.html = NULL;
    VERIFIER_EGAL_TEXTE(extrait_construire(a, &e, EXTRAIT_POINTS_MAX), "");

    /* Revue : le texte des messages transférés suit celui de l'e-mail dans l'extrait. */
    e.texte_inclus = "---------- Message transf\xC3\xA9r\xC3\xA9 ----------\nR\xC3\xA9union lundi";
    VERIFIER_EGAL_TEXTE(extrait_construire(a, &e, EXTRAIT_POINTS_MAX),
                        "---------- Message transf\xC3\xA9r\xC3\xA9 ----------\nR\xC3\xA9union lundi");
    e.texte = "Voir ci-dessous. ";
    VERIFIER_EGAL_TEXTE(extrait_construire(a, &e, EXTRAIT_POINTS_MAX),
                        "Voir ci-dessous.\n\n---------- Message transf\xC3\xA9r\xC3\xA9 ----------\nR\xC3\xA9union lundi");
    e.texte = NULL;
    e.html = "<p>Voir</p>";
    VERIFIER_EGAL_TEXTE(extrait_construire(a, &e, EXTRAIT_POINTS_MAX),
                        "Voir\n\n---------- Message transf\xC3\xA9r\xC3\xA9 ----------\nR\xC3\xA9union lundi");
    arene_liberer(a);
}

void suite_html(void)
{
    LANCER(test_html_base);
    LANCER(test_html_entites);
    LANCER(test_html_outlook_mso);
    LANCER(test_extrait);
}
