/*
 * Composant "partie" : état de la partie partagé entre le jeu et le
 * tableau de bord Web.
 *
 *   Jeu (main.c)  --- met à jour --->  état + historique  ---> tableau de bord
 *   Jeu (main.c)  <-- commandes ----  file de commandes   <--- tableau de bord
 *
 * Tout est protégé par un mutex : le jeu et le serveur Web tournent dans
 * deux tâches FreeRTOS différentes. Aucun accès matériel ici.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include "plateau.h"

/* Commandes envoyées par le maître du jeu (tableau de bord -> ESP32). */
typedef enum {
    CMD_AUCUNE = 0,
    CMD_REINITIALISER,     /* recommencer l'énigme en cours */
    CMD_SUIVANTE,          /* passer à l'énigme suivante */
    CMD_INDICE,            /* donner un indice aux joueurs */
    CMD_NOUVELLE_PARTIE,   /* recommencer toute la partie */
} commande_t;

/* Étape où en est le jeu. */
typedef enum {
    PHASE_DEMARRAGE = 0,
    PHASE_PLACEMENT,       /* on attend la position de départ */
    PHASE_ATTENTE_COUP,    /* position prête : le joueur réfléchit */
    PHASE_BONNE,           /* LED verte */
    PHASE_MAUVAISE,        /* LED rouge */
    PHASE_TERMINEE,        /* les 3 énigmes sont finies */
} phase_t;

/* Type d'une ligne de l'historique (icône dans le tableau de bord). */
typedef enum {
    EVT_INFO = 0,
    EVT_BON,
    EVT_MAUVAIS,
    EVT_INDICE,
    EVT_COMMANDE,
} type_evt_t;

/* Fonction appelée après chaque changement d'état (hors mutex). */
typedef void (*partie_observateur_t)(void);

void partie_init(int nb_enigmes);
void partie_set_observateur(partie_observateur_t fn);

/* --- Côté jeu --------------------------------------------------------- */
void partie_nouvelle(void);
void partie_debut_enigme(int indice, const char *texte, plateau_t depart);
void partie_set_phase(phase_t phase);
void partie_set_plateau(plateau_t p, plateau_t hors_service);
void partie_set_leds(bool verte, bool rouge);
void partie_reussite(void);                       /* énigme réussie */
void partie_passee(void);                         /* énigme passée / abandonnée */
void partie_set_indice(const char *texte, int numero);
void partie_evenement(type_evt_t type, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));

/* Commande suivante du maître du jeu, ou CMD_AUCUNE (non bloquant). */
commande_t partie_lire_commande(void);

/* --- Côté tableau de bord ----------------------------------------------- */
bool partie_envoyer_commande(commande_t cmd);
const char *partie_nom_commande(commande_t cmd);
commande_t partie_commande_depuis_texte(const char *texte);

/* Écrit tout l'état en JSON dans buf. Retourne la longueur, 0 si trop petit. */
size_t partie_json(char *buf, size_t taille);
