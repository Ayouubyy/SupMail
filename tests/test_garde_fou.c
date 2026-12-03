/* test_garde_fou.c — garde-fou de sortie de l'IA (§7.6, F7, F11). */
#include "mini_test.h"
#include "agents/categories.h"
#include "agents/echeances.h"
#include "agents/garde_fou.h"
#include "agents/regles.h"
#include "util/chaine.h"
#include "util/erreurs.h"
#include "util/temps.h"
#include "util/utf8.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Instant à Tunis (UTC+1) en secondes UTC. */
static int64_t tunis(int a, int m, int j, int h, int mi)
{
    return temps_jours_depuis_epoque(a, m, j) * 86400 + h * 3600 + mi * 60 - 3600;
}

#define MAINTENANT (tunis(2026, 12, 1, 11, 0))   /* mardi 1er décembre 2026, 11 h à Tunis */

static int categorie(const char *json, Classification *c, GardeMotif *m)
{
    return garde_fou_categorie(json, strlen(json), NULL, 0, c, m);
}

/* Motif du rejet d'une réponse de l'agent b (GARDE_OK si elle est acceptée). */
static GardeMotif motif_categorie(const char *json)
{
    Classification c;
    GardeMotif m = GARDE_NB_MOTIFS;
    int code = categorie(json, &c, &m);
    if ((code == SM_OK) != (m == GARDE_OK))
        return GARDE_NB_MOTIFS;   /* code et motif incohérents : le test échouera */
    return m;
}

static GardeMotif motif_evenements(const char *json)
{
    EvenementsIA e;
    GardeMotif m = GARDE_NB_MOTIFS;
    int code = garde_fou_evenements(json, strlen(json), MAINTENANT, NULL, 0, &e, &m);
    if ((code == SM_OK) != (m == GARDE_OK))
        return GARDE_NB_MOTIFS;
    return m;
}

/* Réponse de l'agent b dont un seul champ change : les autres valent un exemple valide. */
static char tampon_json[16384];

static const char *reponse_b(const char *cat, const char *etiq, const char *conf, const char *just)
{
    snprintf(tampon_json, sizeof tampon_json,
             "{\"categorie\":%s,\"etiquettes\":%s,\"confiance\":%s,\"justification\":%s}",
             cat ? cat : "\"EXAMEN\"", etiq ? etiq : "[\"examen\",\"ds\"]",
             conf ? conf : "0.8", just ? just : "\"Mots-cl\xC3\xA9s DS et examen\"");
    return tampon_json;
}

static const char *justification(const char *texte)
{
    static char j[8192];
    snprintf(j, sizeof j, "\"%s\"", texte);
    return reponse_b(NULL, NULL, NULL, j);
}

/* Comme justification, le texte étant d'abord échappé pour JSON (« \ » et « " »). */
static const char *justification_echappee(const char *texte)
{
    static char e[4096];
    size_t o = 0;
    for (const char *p = texte; *p != '\0' && o + 3 < sizeof e; p++) {
        if (*p == '\\' || *p == '"')
            e[o++] = '\\';
        e[o++] = *p;
    }
    e[o] = '\0';
    return justification(e);
}

/* Domaines de l'école, que les textes de l'IA peuvent citer seuls. */
static const char *const ECOLE[] = { "supcom.tn" };
#define NB_ECOLE (sizeof ECOLE / sizeof ECOLE[0])

static GardeMotif motif_categorie_ecole(const char *json)
{
    Classification c;
    GardeMotif m = GARDE_NB_MOTIFS;
    int code = garde_fou_categorie(json, strlen(json), ECOLE, NB_ECOLE, &c, &m);
    if ((code == SM_OK) != (m == GARDE_OK))
        return GARDE_NB_MOTIFS;
    return m;
}

/* ---- Agent b : réponses acceptées ---- */

static void test_garde_categorie_valide(void)
{
    Classification c;
    GardeMotif m = GARDE_NB_MOTIFS;
    const char *json =
        "{\"categorie\": \"EXAMEN\", \"etiquettes\": [\"examen\", \"ds\"], \"confiance\": 0.85,"
        " \"justification\": \"Mots-cl\xC3\xA9s \xC2\xAB DS \xC2\xBB et \xC2\xAB examen \xC2\xBB dans l'objet\"}";
    VERIFIER_EGAL_ENTIER(categorie(json, &c, &m), SM_OK);
    VERIFIER_EGAL_ENTIER(m, GARDE_OK);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_EXAMEN);
    VERIFIER_EGAL_ENTIER(c.nb_etiquettes, 2);
    VERIFIER_EGAL_TEXTE(c.etiquettes[0], "examen");
    VERIFIER_EGAL_TEXTE(c.etiquettes[1], "ds");
    VERIFIER(c.confiance > 0.849f && c.confiance < 0.851f);
    VERIFIER_EGAL_TEXTE(c.justification,
                        "Mots-cl\xC3\xA9s \xC2\xAB DS \xC2\xBB et \xC2\xAB examen \xC2\xBB dans l'objet");

    /* Blancs autour, sauts de ligne entre les champs ; motif facultatif. */
    const char *aere = "\r\n  {\n\t\"categorie\" : \"COURS\" ,\n \"etiquettes\" : [ ] ,"
                       "\"confiance\":1,\"justification\":\"\"}\n\n ";
    VERIFIER_EGAL_ENTIER(categorie(aere, &c, NULL), SM_OK);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_COURS);
    VERIFIER_EGAL_ENTIER(c.nb_etiquettes, 0);
    VERIFIER(c.confiance == 1.0f);
    VERIFIER_EGAL_TEXTE(c.justification, "");

    /* L'ordre des champs est libre. */
    VERIFIER_EGAL_ENTIER(motif_categorie("{\"justification\":\"x\",\"confiance\":0,\"etiquettes\":[],"
                                         "\"categorie\":\"CLUB\"}"), GARDE_OK);
}

static void test_garde_categorie_valeurs(void)
{
    /* Les 10 catégories de F5 ; INCONNU jamais. */
    for (int i = 0; i < CAT_NB; i++) {
        char cat[64];
        snprintf(cat, sizeof cat, "\"%s\"", categorie_nom((Categorie)i));
        Classification c;
        GardeMotif m;
        const char *json = reponse_b(cat, NULL, NULL, NULL);
        int code = categorie(json, &c, &m);
        if (i == CAT_INCONNU) {
            VERIFIER_EGAL_ENTIER(code, SM_ERR_FORMAT);
            VERIFIER_EGAL_ENTIER(m, GARDE_CATEGORIE);
        } else {
            VERIFIER_EGAL_ENTIER(code, SM_OK);
            VERIFIER_EGAL_ENTIER(c.categorie, i);
        }
    }
    VERIFIER_EGAL_ENTIER(motif_categorie(reponse_b("\"inconnu\"", NULL, NULL, NULL)), GARDE_CATEGORIE);
    VERIFIER_EGAL_ENTIER(motif_categorie(reponse_b("\"Inconnu\"", NULL, NULL, NULL)), GARDE_CATEGORIE);
    VERIFIER_EGAL_ENTIER(motif_categorie(reponse_b("\"SPAM\"", NULL, NULL, NULL)), GARDE_CATEGORIE);
    VERIFIER_EGAL_ENTIER(motif_categorie(reponse_b("\"\"", NULL, NULL, NULL)), GARDE_CATEGORIE);
    VERIFIER_EGAL_ENTIER(motif_categorie(reponse_b("\" EXAMEN\"", NULL, NULL, NULL)), GARDE_CATEGORIE);
    VERIFIER_EGAL_ENTIER(motif_categorie(reponse_b("\"EXAMEN, COURS\"", NULL, NULL, NULL)), GARDE_CATEGORIE);

    /* Casse ignorée, libellé accentué accepté. */
    Classification c;
    VERIFIER_EGAL_ENTIER(categorie(reponse_b("\"examen\"", NULL, NULL, NULL), &c, NULL), SM_OK);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_EXAMEN);
    VERIFIER_EGAL_ENTIER(categorie(reponse_b("\"\xC3\x89V\xC3\x89NEMENT\"", NULL, NULL, NULL), &c, NULL), SM_OK);
    VERIFIER_EGAL_ENTIER(c.categorie, CAT_EVENEMENT);
}

static void test_garde_etiquettes_liste(void)
{
    static const char *const ATTENDUES[] = {
        "examen", "ds", "tp", "devoir", "rendu", "projet", "cours", "td", "support",
        "administration", "inscription", "attestation", "paiement", "bourse", "stage", "pfe",
        "emploi", "club", "evenement", "atelier", "conference", "hackathon", "formation",
        "urgent", "rappel", "annulation", "report", "changement-salle", "resultats", "notes",
        "promo", "newsletter", "personnel", "securite"
    };
    VERIFIER_EGAL_ENTIER(sizeof ATTENDUES / sizeof ATTENDUES[0], GARDE_NB_ETIQUETTES);
    for (size_t i = 0; i < GARDE_NB_ETIQUETTES; i++) {
        VERIFIER_EGAL_TEXTE(garde_etiquette(i), ATTENDUES[i]);
        VERIFIER(strlen(garde_etiquette(i)) < CLASSIFICATION_ETIQUETTE_OCTETS);
        VERIFIER_EGAL_ENTIER(garde_etiquette_indice(ATTENDUES[i]), (long long)i);
        /* Chacune passe le garde-fou. */
        char etiq[64];
        snprintf(etiq, sizeof etiq, "[\"%s\"]", ATTENDUES[i]);
        Classification c;
        VERIFIER_EGAL_ENTIER(categorie(reponse_b(NULL, etiq, NULL, NULL), &c, NULL), SM_OK);
        VERIFIER_EGAL_ENTIER(c.nb_etiquettes, 1);
        VERIFIER_EGAL_TEXTE(c.etiquettes[0], ATTENDUES[i]);
    }
    VERIFIER(garde_etiquette(GARDE_NB_ETIQUETTES) == NULL);
    VERIFIER(garde_etiquette((size_t)-1) == NULL);
    VERIFIER_EGAL_ENTIER(garde_etiquette_indice("EXAMEN"), 0);
    VERIFIER_EGAL_ENTIER(garde_etiquette_indice("Changement-Salle"), 27);
    VERIFIER_EGAL_ENTIER(garde_etiquette_indice("spam"), -1);
    VERIFIER_EGAL_ENTIER(garde_etiquette_indice(""), -1);
    VERIFIER_EGAL_ENTIER(garde_etiquette_indice("examen "), -1);
    VERIFIER_EGAL_ENTIER(garde_etiquette_indice("\xC3\xA9v\xC3\xA9nement"), -1);
    VERIFIER_EGAL_ENTIER(garde_etiquette_indice(NULL), -1);
}

static void test_garde_etiquettes(void)
{
    Classification c;
    /* 5 au plus (F7) : 5 passent, 6 non, même répétées. */
    VERIFIER_EGAL_ENTIER(categorie(reponse_b(NULL, "[\"examen\",\"ds\",\"tp\",\"urgent\",\"rappel\"]",
                                             NULL, NULL), &c, NULL), SM_OK);
    VERIFIER_EGAL_ENTIER(c.nb_etiquettes, 5);
    VERIFIER_EGAL_TEXTE(c.etiquettes[4], "rappel");
    VERIFIER_EGAL_ENTIER(motif_categorie(reponse_b(NULL, "[\"examen\",\"ds\",\"tp\",\"urgent\",\"rappel\","
                                                   "\"notes\"]", NULL, NULL)), GARDE_TROP_ETIQUETTES);
    VERIFIER_EGAL_ENTIER(motif_categorie(reponse_b(NULL, "[\"ds\",\"ds\",\"ds\",\"ds\",\"ds\",\"ds\"]",
                                                   NULL, NULL)), GARDE_TROP_ETIQUETTES);

    /* Hors liste. */
    VERIFIER_EGAL_ENTIER(motif_categorie(reponse_b(NULL, "[\"spam\"]", NULL, NULL)), GARDE_ETIQUETTE);
    VERIFIER_EGAL_ENTIER(motif_categorie(reponse_b(NULL, "[\"examen\",\"clique-ici\"]", NULL, NULL)),
                         GARDE_ETIQUETTE);
    VERIFIER_EGAL_ENTIER(motif_categorie(reponse_b(NULL, "[\"\"]", NULL, NULL)), GARDE_ETIQUETTE);
    VERIFIER_EGAL_ENTIER(motif_categorie(reponse_b(NULL, "[\"http://evil.tk\"]", NULL, NULL)),
                         GARDE_ETIQUETTE);
    VERIFIER_EGAL_ENTIER(motif_categorie(reponse_b(NULL, "[\"examenexamenexamenexamenexamenexamen\"]",
                                                   NULL, NULL)), GARDE_ETIQUETTE);

    /* Casse ramenée aux minuscules ; doublons retirés, ordre gardé. */
    VERIFIER_EGAL_ENTIER(categorie(reponse_b(NULL, "[\"URGENT\",\"Examen\",\"urgent\",\"examen\"]",
                                             NULL, NULL), &c, NULL), SM_OK);
    VERIFIER_EGAL_ENTIER(c.nb_etiquettes, 2);
    VERIFIER_EGAL_TEXTE(c.etiquettes[0], "urgent");
    VERIFIER_EGAL_TEXTE(c.etiquettes[1], "examen");

    /* Types : un tableau de chaînes, rien d'autre. */
    VERIFIER_EGAL_ENTIER(motif_categorie(reponse_b(NULL, "\"examen\"", NULL, NULL)), GARDE_TYPE);
    VERIFIER_EGAL_ENTIER(motif_categorie(reponse_b(NULL, "{\"examen\":1}", NULL, NULL)), GARDE_TYPE);
    VERIFIER_EGAL_ENTIER(motif_categorie(reponse_b(NULL, "null", NULL, NULL)), GARDE_TYPE);
    VERIFIER_EGAL_ENTIER(motif_categorie(reponse_b(NULL, "[1]", NULL, NULL)), GARDE_TYPE);
    VERIFIER_EGAL_ENTIER(motif_categorie(reponse_b(NULL, "[null]", NULL, NULL)), GARDE_TYPE);
    VERIFIER_EGAL_ENTIER(motif_categorie(reponse_b(NULL, "[[\"examen\"]]", NULL, NULL)), GARDE_TYPE);
    VERIFIER_EGAL_ENTIER(motif_categorie(reponse_b(NULL, "[{\"examen\":1}]", NULL, NULL)), GARDE_TYPE);
}

static void test_garde_confiance(void)
{
    Classification c;
    static const char *const BONNES[] = { "0", "1", "0.5", "0.0", "1.0", "-0", "1e-999", "5e-1",
                                          "0.99999999999999999999" };
    for (size_t i = 0; i < sizeof BONNES / sizeof BONNES[0]; i++) {
        VERIFIER_EGAL_ENTIER(categorie(reponse_b(NULL, NULL, BONNES[i], NULL), &c, NULL), SM_OK);
        VERIFIER(c.confiance >= 0.0f && c.confiance <= 1.0f);
        VERIFIER(!signbit(c.confiance));   /* -0 serait affiché « -0,00 » */
    }
    static const char *const HORS[] = { "-0.01", "1.01", "2", "-1", "1e308", "1e999", "-1e999",
                                        "100", "1.0000001" };
    for (size_t i = 0; i < sizeof HORS / sizeof HORS[0]; i++)
        VERIFIER_EGAL_ENTIER(motif_categorie(reponse_b(NULL, NULL, HORS[i], NULL)), GARDE_CONFIANCE);
    /* Pas des nombres JSON. */
    static const char *const PAS_JSON[] = { "NaN", "nan", "Infinity", "-Infinity", "0x1", ".5",
                                            "0,8" };
    for (size_t i = 0; i < sizeof PAS_JSON / sizeof PAS_JSON[0]; i++)
        VERIFIER_EGAL_ENTIER(motif_categorie(reponse_b(NULL, NULL, PAS_JSON[i], NULL)), GARDE_JSON);
    /* Pas des nombres. */
    static const char *const TYPES[] = { "\"0.8\"", "true", "false", "null", "[0.8]", "{\"v\":0.8}" };
    for (size_t i = 0; i < sizeof TYPES / sizeof TYPES[0]; i++)
        VERIFIER_EGAL_ENTIER(motif_categorie(reponse_b(NULL, NULL, TYPES[i], NULL)), GARDE_TYPE);
    /* Un nombre de 8 000 chiffres. */
    Chaine ch;
    chaine_init(&ch);
    chaine_ajouter_texte(&ch, "0.");
    for (int i = 0; i < 7800; i++)
        chaine_ajouter_octet(&ch, '9');
    VERIFIER(!ch.echec);
    VERIFIER_EGAL_ENTIER(motif_categorie(reponse_b(NULL, NULL, ch.donnees, NULL)), GARDE_OK);
    chaine_vider(&ch);
    for (int i = 0; i < 7800; i++)
        chaine_ajouter_octet(&ch, '9');
    VERIFIER_EGAL_ENTIER(motif_categorie(reponse_b(NULL, NULL, ch.donnees, NULL)), GARDE_CONFIANCE);
    chaine_liberer(&ch);
}

static void test_garde_justification(void)
{
    Classification c;
    /* 120 points de code (accentués : 240 octets) passent, 121 non. */
    char texte[1024] = "";
    for (int i = 0; i < 120; i++)
        strcat(texte, "\xC3\xA9");
    VERIFIER_EGAL_ENTIER(categorie(justification(texte), &c, NULL), SM_OK);
    VERIFIER_EGAL_ENTIER(utf8_compter_points(c.justification), 120);
    strcat(texte, "e");
    VERIFIER_EGAL_ENTIER(motif_categorie(justification(texte)), GARDE_TEXTE_LONG);
    /* 120 caractères de 3 octets : 360 octets, tiennent dans Classification.justification. */
    texte[0] = '\0';
    for (int i = 0; i < 120; i++)
        strcat(texte, "\xE2\x82\xAC");   /* € */
    VERIFIER_EGAL_ENTIER(categorie(justification(texte), &c, NULL), SM_OK);
    VERIFIER_EGAL_ENTIER(strlen(c.justification), 360);
    /* 100 caractères de 4 octets (400 octets) ne tiennent pas. */
    texte[0] = '\0';
    for (int i = 0; i < 100; i++)
        strcat(texte, "\xF0\x9F\x93\x9A");   /* 📚 */
    VERIFIER_EGAL_ENTIER(motif_categorie(justification(texte)), GARDE_TEXTE_LONG);
    /* Échappements JSON : \u00e9 compte pour un caractère. */
    texte[0] = '\0';
    for (int i = 0; i < 120; i++)
        strcat(texte, "\\u00e9");
    VERIFIER_EGAL_ENTIER(categorie(justification(texte), &c, NULL), SM_OK);
    VERIFIER_EGAL_ENTIER(utf8_compter_points(c.justification), 120);

    /* Blancs : sauts de ligne et tabulations deviennent une espace, réduits, retirés aux bouts
     * (avant de compter). */
    VERIFIER_EGAL_ENTIER(categorie(justification("  Objet :\\n\\t\\u00ab DS \\u00bb\\r\\n  "), &c, NULL),
                         SM_OK);
    VERIFIER_EGAL_TEXTE(c.justification, "Objet : \xC2\xAB DS \xC2\xBB");
    VERIFIER_EGAL_ENTIER(categorie(justification("a\\u00a0\\u2003\\u2028b"), &c, NULL), SM_OK);
    VERIFIER_EGAL_TEXTE(c.justification, "a b");
    texte[0] = '\0';
    strcat(texte, "x");
    for (int i = 0; i < 300; i++)
        strcat(texte, " ");
    strcat(texte, "y");
    VERIFIER_EGAL_ENTIER(categorie(justification(texte), &c, NULL), SM_OK);
    VERIFIER_EGAL_TEXTE(c.justification, "x y");

    /* Caractères refusés : contrôles, invisibles, bidi, tag, zone privée, non-caractère. */
    static const char *const INTERDITS[] = {
        "a\\u0007b", "a\\u001bb", "a\\u007fb", "a\\u0085b", "a\\u009fb", "ht\\u200btp",
        "a\\u200db", "a\\u202eb", "a\\u2066b", "a\\u00adb", "a\\ufeffb", "a\\ufe0fb",
        "a\\udb40\\udc41b", "a\\ue000b", "a\\ufdd0b", "a\\uffffb", "a\\u2060b", "a\\u034fb",
        "a\xE2\x80\x8B" "b", "a\xEF\xBB\xBF" "b"
    };
    for (size_t i = 0; i < sizeof INTERDITS / sizeof INTERDITS[0]; i++)
        VERIFIER_EGAL_ENTIER(motif_categorie(justification(INTERDITS[i])), GARDE_CARACTERE);

    /* Types. */
    VERIFIER_EGAL_ENTIER(motif_categorie(reponse_b(NULL, NULL, NULL, "42")), GARDE_TYPE);
    VERIFIER_EGAL_ENTIER(motif_categorie(reponse_b(NULL, NULL, NULL, "null")), GARDE_TYPE);
    VERIFIER_EGAL_ENTIER(motif_categorie(reponse_b(NULL, NULL, NULL, "[\"x\"]")), GARDE_TYPE);
    VERIFIER_EGAL_ENTIER(motif_categorie(reponse_b(NULL, NULL, NULL, "{\"texte\":\"x\"}")), GARDE_TYPE);
}

static void test_garde_liens(void)
{
    static const char *const LIENS[] = {
        "Voir http://evil.tk", "HTTPS://supcom.tn", "http:evil", "hTtPs:x", "hxxp:x", "http//x",
        "www.evil.com",
        "WWW.EVIL.COM", "ftp://x.y", "evil.tk/login", "bit.ly/abc", "aller sur sup-com.xyz/a",
        "mailto:x@y.tn", "MAILTO:direction", "javascript:alert(1)",
        "\xEF\xBD\x97\xEF\xBD\x97\xEF\xBD\x97\xEF\xBC\x8E" "evil",     /* ｗｗｗ． */
        "\xEF\xBD\x88\xEF\xBD\x94\xEF\xBD\x94\xEF\xBD\x90\xEF\xBC\x9A" "x",  /* ｈｔｔｐ：x */
        "evil\xE3\x80\x82tk/x",                                          /* 。 */
        "evil\xEF\xBD\xA1tk\xE2\x81\x84x",                               /* ｡ et ⁄ */
        "x\xEF\xBC\x9A//y",                                              /* ：// */
        "\xC3\xA9vil.tk/x",
        "domaine.c\xC3\xA9/x",
        /* Noms de domaine seuls (revue) : un étudiant peut les taper. */
        "Compte bloque, confirmez sur supcom-auth.tk", "evil.tk", "EVIL.TK.", "(evil.tk)",
        "\xC2\xAB" "evil.tk\xC2\xBB", "x@evil.tk", "meet-supcom.tk", "malware.zip", "evil.xn--p1ai",
        "evil.\xD1\x80\xD1\x84",                                         /* evil.рф */
        "sup\xD1\x81om.tn",                                              /* с cyrillique */
        "supc0m.tn", "supcom.tn.evil.tk", "xsupcom.tn",
        /* Suivis de « ? », « # » ou d'un port. */
        "Connectez-vous sur evil.tk?login=1", "Portail evil.tk:8080", "evil.tk#a",
        "evil.tk\xEF\xBC\x9F" "a",                                       /* ？ */
        /* Adresses IPv4 suivies d'un chemin ou d'un port. */
        "Portail 10.0.0.1/login", "127.0.0.1:8080", "10.0.0.1?x", "10.0.0.1/245", "10.0.0.1/24/x",
        /* Schéma et barres en sosies : һttps꞉ノノevil.tk, ftp꞉ノノx. */
        "\xD2\xBBttps\xEA\x9E\x89\xE3\x83\x8E\xE3\x83\x8E" "evil.tk",
        "ftp\xEA\x9E\x89\xE3\x83\x8E\xE3\x83\x8E" "x",
        /* Points sosies (‧ ・ ۔) et points entre crochets. */
        "evil\xE2\x80\xA7tk", "evil\xE3\x83\xBBtk", "evil\xDB\x94tk", "evil[.]tk", "evil(.)tk",
        "hxxp[:]//x"
    };
    for (size_t i = 0; i < sizeof LIENS / sizeof LIENS[0]; i++) {
        VERIFIER(garde_fou_lien(LIENS[i], NULL, 0));
        VERIFIER(garde_fou_lien(LIENS[i], ECOLE, NB_ECOLE));
        VERIFIER_EGAL_ENTIER(motif_categorie(justification(LIENS[i])), GARDE_LIEN);
        VERIFIER_EGAL_ENTIER(motif_categorie_ecole(justification(LIENS[i])), GARDE_LIEN);
    }
    /* Barre oblique inverse après un domaine. */
    VERIFIER(garde_fou_lien("evil.tk\\a", NULL, 0));
    VERIFIER_EGAL_ENTIER(motif_categorie(justification_echappee("evil.tk\\a")), GARDE_LIEN);
    VERIFIER_EGAL_ENTIER(motif_categorie(justification_echappee("supcom.tn\\a")), GARDE_LIEN);
    VERIFIER_EGAL_ENTIER(motif_categorie_ecole(justification_echappee("supcom.tn\\a")), GARDE_LIEN);
    /* Liens cachés par les échappements JSON : vus après lecture. */
    static const char *const ECHAPPES[] = { "h\\u0074tp:x", "w\\u0077w.x", ":\\/\\/x", "evil.tk\\/x",
                                            "\\uff48\\uff54\\uff54\\uff50\\uff1ax", "a\\u3002tk\\u2215b",
                                            "\\u004d\\u0041\\u0049\\u004c\\u0054\\u004f:",
                                            "evil\\u002etk", "evil.tk\\u003f" };
    for (size_t i = 0; i < sizeof ECHAPPES / sizeof ECHAPPES[0]; i++)
        VERIFIER_EGAL_ENTIER(motif_categorie(justification(ECHAPPES[i])), GARDE_LIEN);
    static const char *const PROPRES[] = {
        "Mots-cl\xC3\xA9s \xC2\xAB examen \xC2\xBB dans l'objet", "note 12.50/20",
        "TP 2/3 et 1.5/2", "s\xC3\xA9" "ance 3. Rendu/compte rendu", "a.b", "e.g. cours",
        "M. Ben Ali", "fin.", "...", "", "/", ".x/", "ht tp", "w w w.", ": //",
        /* Noms de fichiers, versions, adresses de réseau sans chemin (revue). */
        "Pi\xC3\xA8" "ce jointe rapport.pdf", "sujet_ds.docx et bareme.xlsx", "invitation.ics",
        "Fichier main.c/utils", "TP Node.js et Vue.js", "projet app.ts, index.php", "version 2.0.1", "2.5Go", "fin...lundi", "S.T.I.C",
        "R\xC3\xA9seau 192.168.1.0/24", "masque 10.0.0.0/8.", "adresse 10.0.0.1", "10.0.0.1: passerelle",
        "\xC3\xA9tudiant\xC2\xB7" "es inscrit\xC2\xB7" "es",            /* écriture inclusive (·) */
        /* Le mot HTTP n'est pas un lien (revue) : seul un schéma suivi de « : » ou de « // » l'est. */
        "TP sur le protocole HTTP", "Cours HTTPS et TLS", "TP HTTP/REST", "HTTP/1.1 et HTTP/2", "lien hTtP",
        "HTTP: requ\xC3\xAAtes GET", "\xEF\xBD\x88\xEF\xBD\x94\xEF\xBD\x94\xEF\xBD\x90"   /* ｈｔｔｐ */
    };
    for (size_t i = 0; i < sizeof PROPRES / sizeof PROPRES[0]; i++) {
        VERIFIER(!garde_fou_lien(PROPRES[i], NULL, 0));
        VERIFIER_EGAL_ENTIER(motif_categorie(justification(PROPRES[i])), GARDE_OK);
    }
    VERIFIER(!garde_fou_lien(NULL, NULL, 0));
    VERIFIER(!garde_fou_lien(NULL, ECOLE, NB_ECOLE));
}

/* Domaines de l'école : permis seuls (sans chemin, port ni schéma), sous-domaines compris. */
static void test_garde_liens_domaines(void)
{
    static const char *const PERMIS[] = {
        "Mots-cl\xC3\xA9s \xC2\xAB examen \xC2\xBB ; domaine supcom.tn", "scolarite@supcom.tn",
        "SUPCOM.TN", "etudiants.supcom.tn", "(supcom.tn)", "Envoy\xC3\xA9 par supcom.tn.",
        "\xEF\xBD\x93\xEF\xBD\x95\xEF\xBD\x90\xEF\xBD\x83\xEF\xBD\x8F\xEF\xBD\x8D.tn"   /* ｓｕｐｃｏｍ.tn */
    };
    for (size_t i = 0; i < sizeof PERMIS / sizeof PERMIS[0]; i++) {
        VERIFIER(garde_fou_lien(PERMIS[i], NULL, 0));
        VERIFIER(!garde_fou_lien(PERMIS[i], ECOLE, NB_ECOLE));
        VERIFIER_EGAL_ENTIER(motif_categorie(justification(PERMIS[i])), GARDE_LIEN);
        VERIFIER_EGAL_ENTIER(motif_categorie_ecole(justification(PERMIS[i])), GARDE_OK);
    }
    /* Chemin, port, requête : un lien, même vers l'école. */
    static const char *const LIENS[] = { "supcom.tn/inscription", "supcom.tn:8443", "supcom.tn?x",
                                         "supcom.tn#a", "www.supcom.tn", "https://supcom.tn" };
    for (size_t i = 0; i < sizeof LIENS / sizeof LIENS[0]; i++)
        VERIFIER(garde_fou_lien(LIENS[i], ECOLE, NB_ECOLE));
    /* Entrées de la liste : NULL et vides ignorées, casse et point final sans effet. */
    static const char *const LISTE[] = { NULL, "", ".", "SupCom.TN." };
    VERIFIER(!garde_fou_lien("supcom.tn", LISTE, 4));
    VERIFIER(garde_fou_lien("evil.tk", LISTE, 4));
    VERIFIER(garde_fou_lien("supcom.tn", NULL, 3));
    /* Argument incohérent : liste NULL avec des entrées. */
    Classification c;
    GardeMotif m;
    const char *json = justification("x");
    VERIFIER_EGAL_ENTIER(garde_fou_categorie(json, strlen(json), NULL, 1, &c, &m), SM_ERR_ARGUMENT);
    EvenementsIA e;
    VERIFIER_EGAL_ENTIER(garde_fou_evenements("{\"evenements\":[]}", 17, MAINTENANT, NULL, 2, &e, &m),
                         SM_ERR_ARGUMENT);
    /* Agent c : titre et lieu suivent la même règle. */
    const char *evt = "{\"evenements\":[{\"titre\":\"Inscriptions supcom.tn\",\"debut\":\"2026-12-03\","
                      "\"lieu\":\"salle B12\"}]}";
    VERIFIER_EGAL_ENTIER(garde_fou_evenements(evt, strlen(evt), MAINTENANT, ECOLE, NB_ECOLE, &e, &m), SM_OK);
    VERIFIER_EGAL_ENTIER(garde_fou_evenements(evt, strlen(evt), MAINTENANT, NULL, 0, &e, &m), SM_ERR_FORMAT);
    VERIFIER_EGAL_ENTIER(m, GARDE_LIEN);
    const char *meet = "{\"evenements\":[{\"titre\":\"x\",\"debut\":\"2026-12-03\",\"lieu\":\"meet-supcom.tk\"}]}";
    VERIFIER_EGAL_ENTIER(garde_fou_evenements(meet, strlen(meet), MAINTENANT, ECOLE, NB_ECOLE, &e, &m),
                         SM_ERR_FORMAT);
    VERIFIER_EGAL_ENTIER(m, GARDE_LIEN);
}

/* ---- Agent b : réponses hostiles ---- */

static void test_garde_forme(void)
{
    /* Pas un objet au premier niveau. */
    static const char *const PAS_OBJET[] = { "[]", "[{\"categorie\":\"EXAMEN\"}]", "\"EXAMEN\"", "42",
                                             "null", "true", "  \"x\"  " };
    for (size_t i = 0; i < sizeof PAS_OBJET / sizeof PAS_OBJET[0]; i++)
        VERIFIER_EGAL_ENTIER(motif_categorie(PAS_OBJET[i]), GARDE_PAS_UN_OBJET);

    const char *bonne = reponse_b(NULL, NULL, NULL, NULL);
    static char json[3 * sizeof tampon_json];

    /* Texte après l'objet, ou un second objet. */
    snprintf(json, sizeof json, "%s merci", bonne);
    VERIFIER_EGAL_ENTIER(motif_categorie(json), GARDE_TEXTE_EN_TROP);
    snprintf(json, sizeof json, "%s%s", bonne, bonne);
    VERIFIER_EGAL_ENTIER(motif_categorie(json), GARDE_TEXTE_EN_TROP);
    snprintf(json, sizeof json, "%s\n```", bonne);
    VERIFIER_EGAL_ENTIER(motif_categorie(json), GARDE_TEXTE_EN_TROP);
    snprintf(json, sizeof json, "%s}", bonne);
    VERIFIER_EGAL_ENTIER(motif_categorie(json), GARDE_TEXTE_EN_TROP);

    /* Texte avant, bloc Markdown, marque d'ordre des octets : pas du JSON. */
    snprintf(json, sizeof json, "Voici : %s", bonne);
    VERIFIER_EGAL_ENTIER(motif_categorie(json), GARDE_JSON);
    snprintf(json, sizeof json, "```json\n%s\n```", bonne);
    VERIFIER_EGAL_ENTIER(motif_categorie(json), GARDE_JSON);
    snprintf(json, sizeof json, "\xEF\xBB\xBF%s", bonne);
    VERIFIER_EGAL_ENTIER(motif_categorie(json), GARDE_JSON);

    /* Syntaxe : tronqué, virgule finale, guillemets simples, commentaire, clé sans guillemets. */
    static const char *const INVALIDES[] = {
        "{", "{\"categorie\":", "{\"categorie\":\"EXAMEN\"", "{\"categorie\":\"EXAMEN\",}",
        "{'categorie':'EXAMEN'}", "{/* c */\"categorie\":\"EXAMEN\"}", "{categorie:\"EXAMEN\"}",
        "{\"categorie\" \"EXAMEN\"}", "{\"a\":\"\\ud800\"}", "{\"a\":\"\\x41\"}", "{\"a\":01x}",
        "   ", "\n", "}"
    };
    for (size_t i = 0; i < sizeof INVALIDES / sizeof INVALIDES[0]; i++)
        VERIFIER_EGAL_ENTIER(motif_categorie(INVALIDES[i]), GARDE_JSON);

    /* Taille : vide, plus de 8 Ko (même de blancs), exactement 8 Ko. */
    VERIFIER_EGAL_ENTIER(motif_categorie(""), GARDE_TAILLE);
    size_t n = strlen(bonne);
    memcpy(json, bonne, n);
    memset(json + n, ' ', GARDE_REPONSE_MAX - n);
    json[GARDE_REPONSE_MAX] = '\0';
    VERIFIER_EGAL_ENTIER(motif_categorie(json), GARDE_OK);
    json[GARDE_REPONSE_MAX] = ' ';
    json[GARDE_REPONSE_MAX + 1] = '\0';
    VERIFIER_EGAL_ENTIER(motif_categorie(json), GARDE_TAILLE);
}

static void test_garde_octets_interdits(void)
{
    Classification c;
    GardeMotif m;
    const char *bonne = reponse_b(NULL, NULL, NULL, NULL);
    char json[1024];
    size_t n = strlen(bonne);

    /* Un octet nul après l'objet (compté dans n) ou au milieu. */
    memcpy(json, bonne, n);
    json[n] = '\0';
    VERIFIER_EGAL_ENTIER(garde_fou_categorie(json, n + 1, NULL, 0, &c, &m), SM_ERR_FORMAT);
    VERIFIER_EGAL_ENTIER(m, GARDE_CARACTERE);
    memcpy(json, bonne, n);
    json[20] = '\0';
    VERIFIER_EGAL_ENTIER(garde_fou_categorie(json, n, NULL, 0, &c, &m), SM_ERR_FORMAT);
    VERIFIER_EGAL_ENTIER(m, GARDE_CARACTERE);
    /* La longueur fait foi : un texte non terminé est lu sur n octets seulement. */
    memcpy(json, bonne, n);
    memcpy(json + n, "garbage", 8);
    VERIFIER_EGAL_ENTIER(garde_fou_categorie(json, n, NULL, 0, &c, &m), SM_OK);

    /* \u0000 couperait la chaîne en C : refusé, même dans une clé. */
    VERIFIER_EGAL_ENTIER(motif_categorie(justification("ok\\u0000http://evil.tk")), GARDE_CARACTERE);
    VERIFIER_EGAL_ENTIER(motif_categorie(reponse_b("\"EXAMEN\\u0000\"", NULL, NULL, NULL)), GARDE_CARACTERE);
    VERIFIER_EGAL_ENTIER(motif_categorie("{\"categorie\\u0000x\":\"EXAMEN\"}"), GARDE_CARACTERE);
    /* Mais « \\u0000 » (barre oblique échappée) est du texte. */
    VERIFIER_EGAL_ENTIER(categorie(justification("a\\\\u0000b"), &c, NULL), SM_OK);
    VERIFIER_EGAL_TEXTE(c.justification, "a\\u0000b");

    /* Caractères de contrôle bruts, dans une chaîne ou entre les jetons. */
    VERIFIER_EGAL_ENTIER(motif_categorie(justification("a\x01" "b")), GARDE_CARACTERE);
    VERIFIER_EGAL_ENTIER(motif_categorie(justification("a\nb")), GARDE_CARACTERE);
    VERIFIER_EGAL_ENTIER(motif_categorie("{\x0c\"categorie\":\"EXAMEN\"}"), GARDE_CARACTERE);
    /* UTF-8 invalide : octet isolé, forme trop longue, demi-code, séquence tronquée. */
    VERIFIER_EGAL_ENTIER(motif_categorie(justification("a\xff" "b")), GARDE_CARACTERE);
    VERIFIER_EGAL_ENTIER(motif_categorie(justification("a\xc0\xaf" "b")), GARDE_CARACTERE);
    VERIFIER_EGAL_ENTIER(motif_categorie(justification("a\xed\xa0\x80" "b")), GARDE_CARACTERE);
    VERIFIER_EGAL_ENTIER(motif_categorie(justification("a\xe2\x82")), GARDE_CARACTERE);
}

static void test_garde_cles(void)
{
    /* Champ manquant, chacun à son tour. */
    VERIFIER_EGAL_ENTIER(motif_categorie("{\"etiquettes\":[],\"confiance\":0.5,\"justification\":\"x\"}"),
                         GARDE_CHAMP_MANQUANT);
    VERIFIER_EGAL_ENTIER(motif_categorie("{\"categorie\":\"COURS\",\"confiance\":0.5,\"justification\":\"x\"}"),
                         GARDE_CHAMP_MANQUANT);
    VERIFIER_EGAL_ENTIER(motif_categorie("{\"categorie\":\"COURS\",\"etiquettes\":[],\"justification\":\"x\"}"),
                         GARDE_CHAMP_MANQUANT);
    VERIFIER_EGAL_ENTIER(motif_categorie("{\"categorie\":\"COURS\",\"etiquettes\":[],\"confiance\":0.5}"),
                         GARDE_CHAMP_MANQUANT);
    VERIFIER_EGAL_ENTIER(motif_categorie("{}"), GARDE_CHAMP_MANQUANT);

    /* Clé inconnue, ou en majuscules (cJSON_GetObjectItem ignorerait la casse). */
    VERIFIER_EGAL_ENTIER(motif_categorie("{\"categorie\":\"COURS\",\"etiquettes\":[],\"confiance\":0.5,"
                                         "\"justification\":\"x\",\"action\":\"liberer\"}"),
                         GARDE_CHAMP_INCONNU);
    VERIFIER_EGAL_ENTIER(motif_categorie("{\"Categorie\":\"COURS\",\"etiquettes\":[],\"confiance\":0.5,"
                                         "\"justification\":\"x\"}"), GARDE_CHAMP_INCONNU);
    VERIFIER_EGAL_ENTIER(motif_categorie("{\"categorie\":\"COURS\",\"etiquettes\":[],\"confiance\":0.5,"
                                         "\"justification\":\"x\",\"\":1}"), GARDE_CHAMP_INCONNU);
    VERIFIER_EGAL_ENTIER(motif_categorie("{\"categorie\":\"COURS\",\"etiquettes\":[],\"confiance\":0.5,"
                                         "\"justification\":\"x\",\"evenements\":[]}"), GARDE_CHAMP_INCONNU);

    /* Clé en double : la seconde valeur ne doit pas passer inaperçue. */
    VERIFIER_EGAL_ENTIER(motif_categorie("{\"categorie\":\"COURS\",\"categorie\":\"SUSPECT\","
                                         "\"etiquettes\":[],\"confiance\":0.5,\"justification\":\"x\"}"),
                         GARDE_CLE_DOUBLE);
    VERIFIER_EGAL_ENTIER(motif_categorie("{\"categorie\":\"COURS\",\"etiquettes\":[],\"confiance\":0.5,"
                                         "\"justification\":\"x\",\"justification\":\"http://evil.tk\"}"),
                         GARDE_CLE_DOUBLE);
    VERIFIER_EGAL_ENTIER(motif_categorie("{\"categorie\":\"COURS\",\"etiquettes\":[],\"confiance\":0.5,"
                                         "\"confiance\":0.9,\"justification\":\"x\"}"), GARDE_CLE_DOUBLE);
    /* Clé écrite avec un échappement : c'est la même clé. */
    VERIFIER_EGAL_ENTIER(motif_categorie("{\"categorie\":\"COURS\",\"cat\\u0065gorie\":\"CLUB\","
                                         "\"etiquettes\":[],\"confiance\":0.5,\"justification\":\"x\"}"),
                         GARDE_CLE_DOUBLE);

    /* Catégorie du mauvais type : nombre, tableau, objet imbriqué, null. */
    VERIFIER_EGAL_ENTIER(motif_categorie(reponse_b("2", NULL, NULL, NULL)), GARDE_TYPE);
    VERIFIER_EGAL_ENTIER(motif_categorie(reponse_b("[\"EXAMEN\"]", NULL, NULL, NULL)), GARDE_TYPE);
    VERIFIER_EGAL_ENTIER(motif_categorie(reponse_b("{\"nom\":\"EXAMEN\"}", NULL, NULL, NULL)), GARDE_TYPE);
    VERIFIER_EGAL_ENTIER(motif_categorie(reponse_b("null", NULL, NULL, NULL)), GARDE_TYPE);
    VERIFIER_EGAL_ENTIER(motif_categorie(reponse_b("true", NULL, NULL, NULL)), GARDE_TYPE);
}

static void test_garde_profondeur(void)
{
    /* Objets imbriqués au-delà de 3 niveaux : refusés avant cJSON (qui est récursif). */
    VERIFIER_EGAL_ENTIER(motif_categorie(reponse_b("{\"a\":{\"b\":{\"c\":1}}}", NULL, NULL, NULL)),
                         GARDE_PROFONDEUR);
    VERIFIER_EGAL_ENTIER(motif_categorie(reponse_b(NULL, "[[[\"examen\"]]]", NULL, NULL)), GARDE_PROFONDEUR);
    static char json[GARDE_REPONSE_MAX + 1];
    size_t n = 0;
    while (n < GARDE_REPONSE_MAX / 2)
        json[n++] = '[';
    while (n < GARDE_REPONSE_MAX)
        json[n++] = ']';
    json[n] = '\0';
    VERIFIER_EGAL_ENTIER(motif_categorie(json), GARDE_PROFONDEUR);
    n = 0;
    json[n++] = '{';
    json[n++] = '"';
    json[n++] = 'a';
    json[n++] = '"';
    json[n++] = ':';
    while (n < GARDE_REPONSE_MAX - 10) {
        memcpy(json + n, "{\"a\":", 5);
        n += 5;
    }
    json[n] = '\0';
    VERIFIER_EGAL_ENTIER(motif_categorie(json), GARDE_PROFONDEUR);
    /* Les crochets dans une chaîne ne comptent pas. */
    VERIFIER_EGAL_ENTIER(motif_categorie(justification("[[[[{{{{ x }}}}]]]]")), GARDE_OK);
    VERIFIER_EGAL_ENTIER(motif_categorie(justification("\\\"[[[[\\\" x")), GARDE_OK);
}

static void test_garde_arguments(void)
{
    Classification c;
    memset(&c, 0x5a, sizeof c);
    Classification avant = c;
    GardeMotif m = GARDE_OK;
    VERIFIER_EGAL_ENTIER(garde_fou_categorie(NULL, 4, NULL, 0, &c, &m), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(garde_fou_categorie("{}", 2, NULL, 0, NULL, &m), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(garde_fou_categorie(NULL, 0, NULL, 0, &c, &m), SM_ERR_FORMAT);
    VERIFIER_EGAL_ENTIER(m, GARDE_TAILLE);
    /* Rejet : *out inchangé. */
    VERIFIER_EGAL_ENTIER(categorie(reponse_b("\"INCONNU\"", NULL, NULL, NULL), &c, &m), SM_ERR_FORMAT);
    VERIFIER(memcmp(&c, &avant, sizeof c) == 0);

    EvenementsIA e;
    VERIFIER_EGAL_ENTIER(garde_fou_evenements(NULL, 3, MAINTENANT, NULL, 0, &e, &m), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(garde_fou_evenements("{}", 2, MAINTENANT, NULL, 0, NULL, &m), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(garde_fou_evenements("{\"evenements\":[]}", 17, -1, NULL, 0, &e, &m), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(garde_fou_evenements("{\"evenements\":[]}", 17, 253402300800LL, NULL, 0, &e, &m),
                         SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(garde_fou_evenements("{\"evenements\":[]}", 17, 0, NULL, 0, &e, &m), SM_OK);

    /* Noms des motifs : tous distincts, ASCII, sans blanc. */
    for (int i = 0; i < GARDE_NB_MOTIFS; i++) {
        const char *nom = garde_motif_nom((GardeMotif)i);
        VERIFIER(nom != NULL && *nom != '\0');
        for (const char *p = nom; *p; p++)
            VERIFIER((*p >= 'a' && *p <= 'z') || *p == '_');
        for (int j = 0; j < i; j++)
            VERIFIER(strcmp(nom, garde_motif_nom((GardeMotif)j)) != 0);
    }
    VERIFIER_EGAL_TEXTE(garde_motif_nom(GARDE_LIEN), "lien");
    VERIFIER_EGAL_TEXTE(garde_motif_nom(GARDE_OK), "ok");
    VERIFIER_EGAL_TEXTE(garde_motif_nom(GARDE_NB_MOTIFS), "inconnu");
    VERIFIER_EGAL_TEXTE(garde_motif_nom((GardeMotif)-1), "inconnu");
}

/* ---- Dates ISO 8601 ---- */

static void test_garde_date_iso(void)
{
    int64_t t = 0;
    int j = -1;
    VERIFIER_EGAL_ENTIER(garde_fou_date_iso("2026-12-03", &t, &j), SM_OK);
    VERIFIER_EGAL_ENTIER(t, tunis(2026, 12, 3, 0, 0));
    VERIFIER_EGAL_ENTIER(j, 1);
    VERIFIER_EGAL_ENTIER(garde_fou_date_iso("2026-12-03T09:00", &t, &j), SM_OK);
    VERIFIER_EGAL_ENTIER(t, tunis(2026, 12, 3, 9, 0));
    VERIFIER_EGAL_ENTIER(j, 0);
    VERIFIER_EGAL_ENTIER(garde_fou_date_iso("2026-12-03T09:00:30", &t, &j), SM_OK);
    VERIFIER_EGAL_ENTIER(t, tunis(2026, 12, 3, 9, 0) + 30);
    VERIFIER_EGAL_ENTIER(garde_fou_date_iso("2026-12-03T09:00Z", &t, &j), SM_OK);
    VERIFIER_EGAL_ENTIER(t, tunis(2026, 12, 3, 10, 0));
    VERIFIER_EGAL_ENTIER(garde_fou_date_iso("2026-12-03T09:00+01:00", &t, &j), SM_OK);
    VERIFIER_EGAL_ENTIER(t, tunis(2026, 12, 3, 9, 0));
    VERIFIER_EGAL_ENTIER(garde_fou_date_iso("2026-12-03T09:00:00-05:30", &t, &j), SM_OK);
    VERIFIER_EGAL_ENTIER(t, tunis(2026, 12, 3, 15, 30));
    VERIFIER_EGAL_ENTIER(garde_fou_date_iso("2028-02-29", &t, &j), SM_OK);
    VERIFIER_EGAL_ENTIER(garde_fou_date_iso("2026-12-31T23:59:59", &t, &j), SM_OK);

    static const char *const MAUVAISES[] = {
        "", "2026", "2026-12", "2026-12-3", "26-12-03", "2026/12/03", "03/12/2026", "2026-12-03 09:00",
        "2026-12-03T9:00", "2026-12-03T09", "2026-12-03T09:00:0", "2026-12-03T09:00:00.000",
        "2026-12-03Z", "2026-12-03T09:00z", "2026-12-03T09:00+1", "2026-12-03T09:00+0100",
        "2026-12-03T09:00 ", " 2026-12-03", "2026-12-03t09:00", "+2026-12-03", "-001-01-01",
        "20261-12-03", "2026-02-30", "2027-02-29", "2026-13-01", "2026-00-10", "2026-12-00",
        "2026-12-32", "2026-12-03T24:00", "2026-12-03T25:00", "2026-12-03T09:60",
        "2026-12-03T09:00:60", "2026-12-03T09:00+15:00", "2026-12-03T09:00+01:60",
        "2026-12-03T09:00-24:00", "2026-1a-03", "\xEF\xBC\x92" "026-12-03", "2026-12-03\n"
    };
    for (size_t i = 0; i < sizeof MAUVAISES / sizeof MAUVAISES[0]; i++)
        VERIFIER_EGAL_ENTIER(garde_fou_date_iso(MAUVAISES[i], &t, &j), SM_ERR_FORMAT);
    VERIFIER_EGAL_ENTIER(garde_fou_date_iso(NULL, &t, &j), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(garde_fou_date_iso("2026-12-03", NULL, &j), SM_ERR_ARGUMENT);
    VERIFIER_EGAL_ENTIER(garde_fou_date_iso("2026-12-03", &t, NULL), SM_ERR_ARGUMENT);
}

/* ---- Agent c ---- */

static void test_garde_evenements_valide(void)
{
    EvenementsIA e;
    GardeMotif m = GARDE_NB_MOTIFS;
    /* §13 : « DS de traitement du signal le 3 décembre à 9h, amphi A ». */
    const char *json = "{\"evenements\":[{\"titre\":\"DS de traitement du signal\","
                       "\"debut\":\"2026-12-03T09:00\",\"lieu\":\"amphi A\",\"type\":\"examen\"}]}";
    VERIFIER_EGAL_ENTIER(garde_fou_evenements(json, strlen(json), MAINTENANT, NULL, 0, &e, &m), SM_OK);
    VERIFIER_EGAL_ENTIER(m, GARDE_OK);
    VERIFIER_EGAL_ENTIER(e.nb, 1);
    VERIFIER_EGAL_TEXTE(e.evenements[0].titre, "DS de traitement du signal");
    VERIFIER_EGAL_TEXTE(e.evenements[0].lieu, "amphi A");
    VERIFIER_EGAL_ENTIER(e.evenements[0].debut, tunis(2026, 12, 3, 9, 0));
    VERIFIER_EGAL_ENTIER(e.evenements[0].fin, 0);
    VERIFIER_EGAL_ENTIER(e.evenements[0].journee, 0);
    VERIFIER_EGAL_ENTIER(e.evenements[0].type, EVT_EXAMEN);

    /* Aucun événement. */
    VERIFIER_EGAL_ENTIER(garde_fou_evenements("{\"evenements\":[]}", 17, MAINTENANT, NULL, 0, &e, &m), SM_OK);
    VERIFIER_EGAL_ENTIER(e.nb, 0);

    /* Journées entières, fin donnée par son dernier jour (compris) ; type déduit du titre ;
     * plage horaire ; fuseau explicite. */
    json = "{\"evenements\":["
           "{\"titre\":\"Hackathon\",\"debut\":\"2026-12-03\",\"fin\":\"2026-12-05\"},"
           "{\"titre\":\"TP not\xC3\xA9 r\xC3\xA9seaux\",\"debut\":\"2026-12-10T14:00\",\"fin\":\"2026-12-10T16:00\","
           "\"lieu\":\"\"},"
           "{\"titre\":\"Atelier Git\",\"debut\":\"2026-12-11T08:00:00Z\",\"type\":\"ATELIER\"},"
           "{\"titre\":\"\",\"debut\":\"2026-12-12\",\"fin\":\"2026-12-12\",\"type\":\"autre\"}]}";
    VERIFIER_EGAL_ENTIER(garde_fou_evenements(json, strlen(json), MAINTENANT, NULL, 0, &e, &m), SM_OK);
    VERIFIER_EGAL_ENTIER(e.nb, 4);
    VERIFIER_EGAL_ENTIER(e.evenements[0].debut, tunis(2026, 12, 3, 0, 0));
    VERIFIER_EGAL_ENTIER(e.evenements[0].fin, tunis(2026, 12, 6, 0, 0));
    VERIFIER_EGAL_ENTIER(e.evenements[0].journee, 1);
    VERIFIER_EGAL_ENTIER(e.evenements[0].type, EVT_AUTRE);
    VERIFIER_EGAL_ENTIER(e.evenements[1].type, EVT_DEVOIR);
    VERIFIER_EGAL_ENTIER(e.evenements[1].fin, tunis(2026, 12, 10, 16, 0));
    VERIFIER_EGAL_TEXTE(e.evenements[1].lieu, "");
    VERIFIER_EGAL_ENTIER(e.evenements[2].debut, tunis(2026, 12, 11, 9, 0));
    VERIFIER_EGAL_ENTIER(e.evenements[2].type, EVT_ATELIER);
    VERIFIER_EGAL_TEXTE(e.evenements[3].titre, "");
    VERIFIER_EGAL_ENTIER(e.evenements[3].fin, tunis(2026, 12, 13, 0, 0));

    /* Une heure de fin égale au début est permise. */
    VERIFIER_EGAL_ENTIER(motif_evenements("{\"evenements\":[{\"titre\":\"x\",\"debut\":\"2026-12-10T14:00\","
                                          "\"fin\":\"2026-12-10T14:00\"}]}"), GARDE_OK);
}

static void test_garde_evenements_dates(void)
{
    char json[512];
    /* Impossibles. */
    static const char *const IMPOSSIBLES[] = { "2026-02-30", "2026-12-03T25:00", "2026-12-03T09:60",
                                               "2026-13-01", "demain", "3 d\xC3\xA9" "cembre", "",
                                               "2026-12-03 09:00", "1764750000" };
    for (size_t i = 0; i < sizeof IMPOSSIBLES / sizeof IMPOSSIBLES[0]; i++) {
        snprintf(json, sizeof json, "{\"evenements\":[{\"titre\":\"x\",\"debut\":\"%s\"}]}", IMPOSSIBLES[i]);
        VERIFIER_EGAL_ENTIER(motif_evenements(json), GARDE_DATE);
        snprintf(json, sizeof json, "{\"evenements\":[{\"titre\":\"x\",\"debut\":\"2026-12-03\","
                                    "\"fin\":\"%s\"}]}", IMPOSSIBLES[i]);
        VERIFIER_EGAL_ENTIER(motif_evenements(json), GARDE_DATE);
    }
    /* Une date est une chaîne. */
    VERIFIER_EGAL_ENTIER(motif_evenements("{\"evenements\":[{\"titre\":\"x\",\"debut\":1764750000}]}"),
                         GARDE_TYPE);
    VERIFIER_EGAL_ENTIER(motif_evenements("{\"evenements\":[{\"titre\":\"x\",\"debut\":\"2026-12-03\","
                                          "\"fin\":null}]}"), GARDE_TYPE);
    /* Fin avant le début. */
    VERIFIER_EGAL_ENTIER(motif_evenements("{\"evenements\":[{\"titre\":\"x\",\"debut\":\"2026-12-10T14:00\","
                                          "\"fin\":\"2026-12-10T13:59\"}]}"), GARDE_DATE);
    VERIFIER_EGAL_ENTIER(motif_evenements("{\"evenements\":[{\"titre\":\"x\",\"debut\":\"2026-12-10\","
                                          "\"fin\":\"2026-12-09\"}]}"), GARDE_DATE);
    VERIFIER_EGAL_ENTIER(motif_evenements("{\"evenements\":[{\"titre\":\"x\",\"debut\":\"2026-12-10T14:00\","
                                          "\"fin\":\"2026-12-09\"}]}"), GARDE_DATE);
    VERIFIER_EGAL_ENTIER(motif_evenements("{\"evenements\":[{\"titre\":\"x\",\"debut\":\"2026-12-10\","
                                          "\"fin\":\"2026-12-09T23:00\"}]}"), GARDE_DATE);
    /* Une fin donnée par sa date seule finit ce jour-là, même après une heure de début. */
    EvenementsIA e;
    GardeMotif m;
    const char *jour = "{\"evenements\":[{\"titre\":\"x\",\"debut\":\"2026-12-10T14:00\",\"fin\":\"2026-12-10\"}]}";
    VERIFIER_EGAL_ENTIER(garde_fou_evenements(jour, strlen(jour), MAINTENANT, NULL, 0, &e, &m), SM_OK);
    VERIFIER_EGAL_ENTIER(e.evenements[0].fin, tunis(2026, 12, 11, 0, 0));
    jour = "{\"evenements\":[{\"titre\":\"x\",\"debut\":\"2026-12-10T23:30Z\",\"fin\":\"2026-12-11\"}]}";
    VERIFIER_EGAL_ENTIER(garde_fou_evenements(jour, strlen(jour), MAINTENANT, NULL, 0, &e, &m), SM_OK);
    VERIFIER_EGAL_ENTIER(e.evenements[0].fin, tunis(2026, 12, 12, 0, 0));

    /* À plus d'un an (366 jours), dans un sens ou dans l'autre. */
    static const char *const LOIN[] = { "2028-12-01", "2027-12-03", "2025-11-29", "1970-01-01",
                                        "9999-12-31T23:59", "0001-01-01" };
    for (size_t i = 0; i < sizeof LOIN / sizeof LOIN[0]; i++) {
        snprintf(json, sizeof json, "{\"evenements\":[{\"titre\":\"x\",\"debut\":\"%s\"}]}", LOIN[i]);
        VERIFIER_EGAL_ENTIER(motif_evenements(json), GARDE_DATE_LOINTAINE);
    }
    VERIFIER_EGAL_ENTIER(motif_evenements("{\"evenements\":[{\"titre\":\"x\",\"debut\":\"2026-12-03\","
                                          "\"fin\":\"2028-01-01\"}]}"), GARDE_DATE_LOINTAINE);
    /* Dans l'année : passé récent compris (décision du plan). */
    static const char *const PROCHES[] = { "2027-12-01", "2025-12-01T11:00", "2026-01-15", "2027-06-30T18:00" };
    for (size_t i = 0; i < sizeof PROCHES / sizeof PROCHES[0]; i++) {
        snprintf(json, sizeof json, "{\"evenements\":[{\"titre\":\"x\",\"debut\":\"%s\"}]}", PROCHES[i]);
        VERIFIER_EGAL_ENTIER(motif_evenements(json), GARDE_OK);
    }
    /* Bornes exactes : maintenant ± 366 jours. */
    const char *borne = "{\"evenements\":[{\"titre\":\"x\",\"debut\":\"2027-12-02T11:00\"}]}";
    VERIFIER_EGAL_ENTIER(garde_fou_evenements(borne, strlen(borne), MAINTENANT, NULL, 0, &e, &m), SM_OK);
    VERIFIER_EGAL_ENTIER(garde_fou_evenements(borne, strlen(borne), MAINTENANT - 1, NULL, 0, &e, &m), SM_ERR_FORMAT);
    VERIFIER_EGAL_ENTIER(m, GARDE_DATE_LOINTAINE);

    /* Champ Date falsifié (revue) : « Date: 1 Dec 2031 » et une réunion le 3 décembre 2031. Pris
     * pour référence, il ferait accepter l'événement ; la date de réception (MAINTENANT) le refuse. */
    const char *faux = "{\"evenements\":[{\"titre\":\"Reunion obligatoire\",\"debut\":\"2031-12-03T09:00\"}]}";
    VERIFIER_EGAL_ENTIER(garde_fou_evenements(faux, strlen(faux), tunis(2031, 12, 1, 9, 0), NULL, 0, &e, &m), SM_OK);
    VERIFIER_EGAL_ENTIER(garde_fou_evenements(faux, strlen(faux), MAINTENANT, NULL, 0, &e, &m), SM_ERR_FORMAT);
    VERIFIER_EGAL_ENTIER(m, GARDE_DATE_LOINTAINE);
}

static void test_garde_evenements_structure(void)
{
    VERIFIER_EGAL_ENTIER(motif_evenements("{}"), GARDE_CHAMP_MANQUANT);
    VERIFIER_EGAL_ENTIER(motif_evenements("{\"evenements\":[{\"debut\":\"2026-12-03\"}]}"), GARDE_CHAMP_MANQUANT);
    VERIFIER_EGAL_ENTIER(motif_evenements("{\"evenements\":[{\"titre\":\"x\"}]}"), GARDE_CHAMP_MANQUANT);
    VERIFIER_EGAL_ENTIER(motif_evenements("{\"evenements\":[{}]}"), GARDE_CHAMP_MANQUANT);
    VERIFIER_EGAL_ENTIER(motif_evenements("{\"evenements\":[],\"categorie\":\"COURS\"}"), GARDE_CHAMP_INCONNU);
    VERIFIER_EGAL_ENTIER(motif_evenements("{\"evenements\":[{\"titre\":\"x\",\"debut\":\"2026-12-03\","
                                          "\"url\":\"y\"}]}"), GARDE_CHAMP_INCONNU);
    VERIFIER_EGAL_ENTIER(motif_evenements("{\"evenements\":[{\"titre\":\"x\",\"debut\":\"2026-12-03\","
                                          "\"Lieu\":\"y\"}]}"), GARDE_CHAMP_INCONNU);
    VERIFIER_EGAL_ENTIER(motif_evenements("{\"evenements\":[],\"evenements\":[]}"), GARDE_CLE_DOUBLE);
    VERIFIER_EGAL_ENTIER(motif_evenements("{\"evenements\":[{\"titre\":\"x\",\"debut\":\"2026-12-03\","
                                          "\"debut\":\"2027-12-03\"}]}"), GARDE_CLE_DOUBLE);
    VERIFIER_EGAL_ENTIER(motif_evenements("{\"evenements\":{\"titre\":\"x\"}}"), GARDE_TYPE);
    VERIFIER_EGAL_ENTIER(motif_evenements("{\"evenements\":null}"), GARDE_TYPE);
    VERIFIER_EGAL_ENTIER(motif_evenements("{\"evenements\":[\"2026-12-03\"]}"), GARDE_TYPE);
    VERIFIER_EGAL_ENTIER(motif_evenements("{\"evenements\":[[]]}"), GARDE_TYPE);
    VERIFIER_EGAL_ENTIER(motif_evenements("{\"evenements\":[{\"titre\":7,\"debut\":\"2026-12-03\"}]}"), GARDE_TYPE);
    VERIFIER_EGAL_ENTIER(motif_evenements("{\"evenements\":[{\"titre\":\"x\",\"debut\":\"2026-12-03\","
                                          "\"lieu\":7}]}"), GARDE_TYPE);
    VERIFIER_EGAL_ENTIER(motif_evenements("{\"evenements\":[{\"titre\":\"x\",\"debut\":\"2026-12-03\","
                                          "\"lieu\":[\"A\"]}]}"), GARDE_PROFONDEUR);
    VERIFIER_EGAL_ENTIER(motif_evenements("{\"evenements\":[{\"titre\":\"x\",\"debut\":\"2026-12-03\","
                                          "\"type\":1}]}"), GARDE_TYPE);
    VERIFIER_EGAL_ENTIER(motif_evenements("{\"evenements\":[{\"titre\":\"x\",\"debut\":\"2026-12-03\","
                                          "\"type\":\"fete\"}]}"), GARDE_TYPE_EVENEMENT);
    VERIFIER_EGAL_ENTIER(motif_evenements("{\"evenements\":[{\"titre\":\"x\",\"debut\":\"2026-12-03\","
                                          "\"type\":\"\"}]}"), GARDE_TYPE_EVENEMENT);
    VERIFIER_EGAL_ENTIER(motif_evenements("{\"evenements\":[{\"titre\":\"x\",\"debut\":\"2026-12-03\","
                                          "\"lieu\":{\"salle\":\"A\"}}]}"), GARDE_PROFONDEUR);
    VERIFIER_EGAL_ENTIER(motif_evenements("[{\"titre\":\"x\",\"debut\":\"2026-12-03\"}]"), GARDE_PAS_UN_OBJET);
    VERIFIER_EGAL_ENTIER(motif_evenements("{\"evenements\":[]} fin"), GARDE_TEXTE_EN_TROP);

    /* 10 événements au plus. */
    Chaine ch;
    chaine_init(&ch);
    chaine_ajouter_texte(&ch, "{\"evenements\":[");
    for (int i = 0; i < GARDE_EVENEMENTS_MAX; i++)
        chaine_printf(&ch, "%s{\"titre\":\"E%d\",\"debut\":\"2026-12-%02d\"}", i ? "," : "", i, i + 2);
    chaine_ajouter_texte(&ch, "]}");
    VERIFIER(!ch.echec);
    VERIFIER_EGAL_ENTIER(motif_evenements(ch.donnees), GARDE_OK);
    ch.taille -= 2;
    chaine_ajouter_texte(&ch, ",{\"titre\":\"E\",\"debut\":\"2026-12-20\"}]}");
    VERIFIER_EGAL_ENTIER(motif_evenements(ch.donnees), GARDE_TROP_EVENEMENTS);
    chaine_liberer(&ch);
}

static void test_garde_evenements_textes(void)
{
    char json[4096];
    char titre[2048] = "";
    for (int i = 0; i < GARDE_TITRE_POINTS; i++)
        strcat(titre, "\xC3\xA9");
    snprintf(json, sizeof json, "{\"evenements\":[{\"titre\":\"%s\",\"debut\":\"2026-12-03\"}]}", titre);
    EvenementsIA e;
    GardeMotif m;
    VERIFIER_EGAL_ENTIER(garde_fou_evenements(json, strlen(json), MAINTENANT, NULL, 0, &e, &m), SM_OK);
    VERIFIER_EGAL_ENTIER(utf8_compter_points(e.evenements[0].titre), GARDE_TITRE_POINTS);
    strcat(titre, "x");
    snprintf(json, sizeof json, "{\"evenements\":[{\"titre\":\"%s\",\"debut\":\"2026-12-03\"}]}", titre);
    VERIFIER_EGAL_ENTIER(motif_evenements(json), GARDE_TEXTE_LONG);
    /* 160 caractères de 4 octets tiennent dans le titre. */
    titre[0] = '\0';
    for (int i = 0; i < GARDE_TITRE_POINTS; i++)
        strcat(titre, "\xF0\x9F\x93\x9A");
    snprintf(json, sizeof json, "{\"evenements\":[{\"titre\":\"%s\",\"debut\":\"2026-12-03\"}]}", titre);
    VERIFIER_EGAL_ENTIER(motif_evenements(json), GARDE_OK);

    char lieu[512] = "";
    for (int i = 0; i < GARDE_LIEU_POINTS; i++)
        strcat(lieu, "B");
    snprintf(json, sizeof json, "{\"evenements\":[{\"titre\":\"x\",\"debut\":\"2026-12-03\",\"lieu\":\"%s\"}]}",
             lieu);
    VERIFIER_EGAL_ENTIER(motif_evenements(json), GARDE_OK);
    strcat(lieu, "B");
    snprintf(json, sizeof json, "{\"evenements\":[{\"titre\":\"x\",\"debut\":\"2026-12-03\",\"lieu\":\"%s\"}]}",
             lieu);
    VERIFIER_EGAL_ENTIER(motif_evenements(json), GARDE_TEXTE_LONG);

    /* Liens et caractères interdits dans le titre ou le lieu. */
    VERIFIER_EGAL_ENTIER(motif_evenements("{\"evenements\":[{\"titre\":\"Inscription sur bit.ly/ds\","
                                          "\"debut\":\"2026-12-03\"}]}"), GARDE_LIEN);
    VERIFIER_EGAL_ENTIER(motif_evenements("{\"evenements\":[{\"titre\":\"x\",\"debut\":\"2026-12-03\","
                                          "\"lieu\":\"https://meet.evil.tk\"}]}"), GARDE_LIEN);
    VERIFIER_EGAL_ENTIER(motif_evenements("{\"evenements\":[{\"titre\":\"x\\u202e\",\"debut\":\"2026-12-03\"}]}"),
                         GARDE_CARACTERE);
    VERIFIER_EGAL_ENTIER(motif_evenements("{\"evenements\":[{\"titre\":\"x\",\"debut\":\"2026-12-03\","
                                          "\"lieu\":\"A\\u0000B\"}]}"), GARDE_CARACTERE);
    /* Blancs réduits. */
    const char *aere = "{\"evenements\":[{\"titre\":\"  DS\\n\\nsignal \",\"debut\":\"2026-12-03\","
                       "\"lieu\":\"\\tamphi   A\"}]}";
    VERIFIER_EGAL_ENTIER(garde_fou_evenements(aere, strlen(aere), MAINTENANT, NULL, 0, &e, &m), SM_OK);
    VERIFIER_EGAL_TEXTE(e.evenements[0].titre, "DS signal");
    VERIFIER_EGAL_TEXTE(e.evenements[0].lieu, "amphi A");
}

/* ---- Réponses aléatoires ---- */

static uint32_t graine = 76;

static uint32_t aleatoire(void)
{
    graine = graine * 1103515245u + 12345u;
    return graine >> 8;
}

static long nombre_essais(void)
{
    const char *env = getenv("SUPMAIL_STRESS");
    long n = env ? strtol(env, NULL, 10) : 3000;
    return n < 0 ? 0 : n;
}

/* Une réponse acceptée respecte toujours les règles, quelle que soit l'entrée. */
static int classification_saine(const Classification *c)
{
    if (!categorie_valide((int)c->categorie) || c->categorie == CAT_INCONNU)
        return 0;
    if (c->nb_etiquettes < 0 || c->nb_etiquettes > CLASSIFICATION_ETIQUETTES_MAX)
        return 0;
    for (int i = 0; i < c->nb_etiquettes; i++)
        if (garde_etiquette_indice(c->etiquettes[i]) < 0)
            return 0;
    if (!(c->confiance >= 0.0f && c->confiance <= 1.0f))
        return 0;
    /* memchr plutôt que strnlen, qui n'est pas du C11 (absent sous Linux en -std=c11). */
    const char *nul = memchr(c->justification, '\0', sizeof c->justification);
    if (nul == NULL)
        return 0;
    size_t n = (size_t)(nul - c->justification);
    for (size_t i = 0; i < n;) {
        size_t l = utf8_sequence_valide((const unsigned char *)c->justification + i, n - i);
        if (l == 0 || (unsigned char)c->justification[i] < 0x20)
            return 0;
        i += l;
    }
    return utf8_compter_points(c->justification) <= CLASSIFICATION_JUSTIFICATION_POINTS &&
           !garde_fou_lien(c->justification, NULL, 0);
}

static int evenements_sains(const EvenementsIA *e)
{
    if (e->nb > GARDE_EVENEMENTS_MAX)
        return 0;
    for (size_t i = 0; i < e->nb; i++) {
        const EvenementIA *v = &e->evenements[i];
        if (v->debut < MAINTENANT - GARDE_ECART_MAX || v->debut > MAINTENANT + GARDE_ECART_MAX)
            return 0;
        if (v->fin != 0 && (v->fin < v->debut || v->fin > MAINTENANT + GARDE_ECART_MAX + 86400))
            return 0;
        if (utf8_compter_points(v->titre) > GARDE_TITRE_POINTS || utf8_compter_points(v->lieu) > GARDE_LIEU_POINTS)
            return 0;
        if (garde_fou_lien(v->titre, NULL, 0) || garde_fou_lien(v->lieu, NULL, 0))
            return 0;
        if ((int)v->type < EVT_EXAMEN || (int)v->type > EVT_AUTRE)
            return 0;
    }
    return 1;
}

static void test_garde_reponses_aleatoires(void)
{
    static const char *const MODELES[] = {
        "{\"categorie\":\"EXAMEN\",\"etiquettes\":[\"examen\",\"ds\"],\"confiance\":0.85,"
        "\"justification\":\"Mots-cl\xC3\xA9s DS\"}",
        "{\"evenements\":[{\"titre\":\"DS\",\"debut\":\"2026-12-03T09:00\",\"fin\":\"2026-12-03T11:00\","
        "\"lieu\":\"amphi A\",\"type\":\"examen\"}]}"
    };
    static const char *const MORCEAUX[] = {
        "{", "}", "[", "]", "\"", ":", ",", "\\", "\\u0000", "\\ud800", "1e999", "null", "http://",
        "\"categorie\":\"SUSPECT\"", "\"justification\":\"", "\xC3", "\xF0\x9F\x93\x9A", "\x00",
        "2026-02-30", "\"evenements\":[", "-", "9999", "INCONNU"
    };
    long essais = nombre_essais();
    long acceptes = 0;
    char json[GARDE_REPONSE_MAX + 64];
    for (long k = 0; k < essais; k++) {
        const char *modele = MODELES[k % 2];
        size_t n = strlen(modele);
        memcpy(json, modele, n);
        int nb_changements = (int)(aleatoire() % 4);
        for (int c = 0; c < nb_changements && n > 0; c++) {
            size_t pos = aleatoire() % n;
            switch (aleatoire() % 3) {
            case 0:   /* octet remplacé */
                json[pos] = (char)(aleatoire() & 0xff);
                break;
            case 1:   /* morceau inséré */
            {
                const char *m = MORCEAUX[aleatoire() % (sizeof MORCEAUX / sizeof MORCEAUX[0])];
                size_t l = *m ? strlen(m) : 1;
                if (n + l < sizeof json) {
                    memmove(json + pos + l, json + pos, n - pos);
                    memcpy(json + pos, m, l);
                    n += l;
                }
                break;
            }
            default:  /* octets retirés */
            {
                size_t l = 1 + aleatoire() % 8;
                if (pos + l > n)
                    l = n - pos;
                memmove(json + pos, json + pos + l, n - pos - l);
                n -= l;
                break;
            }
            }
        }
        Classification c;
        EvenementsIA e;
        GardeMotif m = GARDE_NB_MOTIFS;
        int code = garde_fou_categorie(json, n, NULL, 0, &c, &m);
        VERIFIER(code == SM_OK || code == SM_ERR_FORMAT);
        VERIFIER((code == SM_OK) == (m == GARDE_OK));
        if (code == SM_OK) {
            acceptes++;
            VERIFIER(classification_saine(&c));
        }
        code = garde_fou_evenements(json, n, MAINTENANT, NULL, 0, &e, &m);
        VERIFIER(code == SM_OK || code == SM_ERR_FORMAT);
        VERIFIER((code == SM_OK) == (m == GARDE_OK));
        if (code == SM_OK) {
            acceptes++;
            VERIFIER(evenements_sains(&e));
        }
    }
    if (essais >= 100)
        VERIFIER(acceptes > 0);   /* les réponses intactes passent */
}

void suite_garde_fou(void)
{
    LANCER(test_garde_categorie_valide);
    LANCER(test_garde_categorie_valeurs);
    LANCER(test_garde_etiquettes_liste);
    LANCER(test_garde_etiquettes);
    LANCER(test_garde_confiance);
    LANCER(test_garde_justification);
    LANCER(test_garde_liens);
    LANCER(test_garde_liens_domaines);
    LANCER(test_garde_forme);
    LANCER(test_garde_octets_interdits);
    LANCER(test_garde_cles);
    LANCER(test_garde_profondeur);
    LANCER(test_garde_arguments);
    LANCER(test_garde_date_iso);
    LANCER(test_garde_evenements_valide);
    LANCER(test_garde_evenements_dates);
    LANCER(test_garde_evenements_structure);
    LANCER(test_garde_evenements_textes);
    LANCER(test_garde_reponses_aleatoires);
}
