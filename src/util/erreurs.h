/*
 * erreurs.h — codes de retour communs à tout SupMail.
 * Toute fonction qui peut échouer renvoie un SmCode (SM_OK = 0 en cas de succès).
 */
#ifndef SUPMAIL_ERREURS_H
#define SUPMAIL_ERREURS_H

typedef enum {
    SM_OK = 0,
    SM_ERR_MEMOIRE,      /* allocation impossible ou taille qui déborde */
    SM_ERR_FORMAT,       /* entrée mal formée (rejet structurel) */
    SM_ERR_PROFONDEUR,   /* imbrication MIME trop profonde */
    SM_ERR_LIMITE,       /* trop de parties, d'en-têtes, ou ligne trop longue */
    SM_ERR_TAILLE,       /* fichier trop gros */
    SM_ERR_ES,           /* erreur d'entrée/sortie (fichier, dossier) */
    SM_ERR_BD,           /* erreur de base de données */
    SM_ERR_DOUBLON,      /* l'e-mail est déjà enregistré */
    SM_ERR_VERROU,       /* le verrou est déjà pris par un autre processus */
    SM_ERR_INTROUVABLE,  /* identifiant ou fichier inexistant */
    SM_ERR_ARGUMENT      /* argument invalide */
} SmCode;

/* Nom du code sous forme de texte ("SM_OK", "SM_ERR_FORMAT"…), "SM_INCONNU" sinon. */
const char *sm_code_texte(int code);

#endif
