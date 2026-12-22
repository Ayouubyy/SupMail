/*
 * test_main.c — point d'entrée du binaire de tests.
 * Usage : build/tests [prefixe]  (ne lance que les tests dont le nom commence par prefixe)
 */
#include "mini_test.h"

void suite_cadre(void);
void suite_arene(void);
void suite_sha256(void);
void suite_utf8_temps(void);
void suite_plateforme(void);
void suite_decodage(void);
void suite_charset(void);
void suite_entetes(void);
void suite_parametres(void);
void suite_adresses_dates(void);
void suite_mime(void);
void suite_fixtures(void);
void suite_html(void);
void suite_empreinte(void);
void suite_stockage(void);
void suite_traitement(void);
void suite_surveillance(void);
void suite_cli(void);
void suite_robustesse(void);
void suite_rapport(void);
void suite_capture_macro(void);
void suite_programme(void);
void suite_porte(void);
void suite_pieces(void);
void suite_masquage(void);
void suite_extraction(void);
void suite_expediteur(void);
void suite_regles(void);
void suite_echeances(void);
void suite_ics(void);
void suite_ressources(void);
void suite_ressources_embarquer(void);
void suite_serveur(void);
void suite_dates_texte(void);
void suite_encodage(void);
void suite_securite(void);
void suite_quarantaine(void);
void suite_terminal(void);
void suite_pieges(void);
void suite_client_ia(void);
void suite_garde_fou(void);
void suite_prompt(void);
void suite_orchestrateur(void);
void suite_api(void);
void suite_bout_en_bout(void);
void suite_contexte_ia(void);
void suite_agent_categorie(void);
void suite_agent_evenements(void);
void suite_sentinelle(void);
void suite_decision(void);
void suite_relecteur(void);
void suite_agents_ia(void);
void suite_export_ics(void);
void suite_reglages(void);
void suite_evaluation(void);

int main(int argc, char **argv)
{
    if (argc > 1)
        mt_definir_filtre(argv[1]);

    suite_cadre();
    suite_arene();
    suite_sha256();
    suite_utf8_temps();
    suite_plateforme();
    suite_decodage();
    suite_charset();
    suite_entetes();
    suite_parametres();
    suite_adresses_dates();
    suite_mime();
    suite_fixtures();
    suite_html();
    suite_empreinte();
    suite_stockage();
    suite_traitement();
    suite_surveillance();
    suite_cli();
    suite_robustesse();
    suite_rapport();
    suite_capture_macro();
    suite_programme();
    suite_porte();
    suite_pieces();
    suite_masquage();
    suite_extraction();
    suite_expediteur();
    suite_regles();
    suite_echeances();
    suite_ics();
    suite_ressources();
    suite_ressources_embarquer();
    suite_serveur();
    suite_dates_texte();
    suite_encodage();
    suite_securite();
    suite_quarantaine();
    suite_terminal();
    suite_pieges();
    suite_client_ia();
    suite_garde_fou();
    suite_prompt();
    suite_orchestrateur();
    suite_api();
    suite_bout_en_bout();
    suite_contexte_ia();
    suite_agent_categorie();
    suite_agent_evenements();
    suite_sentinelle();
    suite_decision();
    suite_relecteur();
    suite_agents_ia();
    suite_export_ics();
    suite_reglages();
    suite_evaluation();

    return mt_resume();
}
