/*
 * Damier quiz - ESP32 (ESP-IDF, C) - Remise 2 : version connectée
 *
 * Déroulement de chaque énigme :
 *   1. On affiche l'énigme et la position de départ à placer.
 *   2. On attend que les pions soient exactement à cette position.
 *   3. Le joueur fait son coup.
 *        - Position attendue atteinte        -> LED verte tout de suite.
 *        - Un pion posé ailleurs, et le plateau
 *          ne bouge plus pendant 3 secondes  -> LED rouge.
 *      (Le délai laisse le temps de retirer un pion capturé.)
 *        - Un pion a disparu du plateau (posé sur une case sans reed
 *          ou gardé dans la main) pendant 5 secondes -> LED rouge.
 *   4. Mauvaise réponse : on remet les pions au départ de la même
 *      énigme et on réessaie. Bonne réponse : énigme suivante.
 *
 * Nouveau (remise 2) : tableau de bord Web du maître du jeu.
 *   - Chaque changement (plateau, LEDs, énigme, coups) est publié dans le
 *     composant "partie", que le serveur Web pousse au navigateur.
 *   - Le maître du jeu peut envoyer des commandes, lues ici entre deux
 *     lectures du plateau : réinitialiser l'énigme, passer à la suivante,
 *     envoyer un indice, recommencer la partie.
 *   - Le jeu fonctionne aussi sans Wi-Fi (comme à la remise 1).
 */
#include <stdio.h>
#include <stdbool.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "plateau.h"
#include "leds.h"
#include "quiz.h"
#include "partie.h"
#include "reseau.h"
#include "tableau_bord.h"

#define PERIODE_MS             20
#define DELAI_CONFIRMATION_MS  3000
#define DELAI_PION_PERDU_MS    5000

/* Comment se termine l'attente d'un coup. */
typedef enum {
    FIN_AUCUNE,            /* rien : on continue d'attendre */
    FIN_INDICE,            /* un indice vient d'être donné : on continue */
    FIN_BONNE,
    FIN_MAUVAISE,
    FIN_REINITIALISER,
    FIN_SUIVANTE,
    FIN_NOUVELLE_PARTIE,
} fin_t;

static plateau_t hors_service;
static int indices_donnes;     /* pour l'énigme en cours */
static bool derniere_enigme;   /* "Passer" devient "Abandonner" */

static void afficher_plateau(const char *prefixe, plateau_t p)
{
    char buf[64];
    plateau_formater(p, buf, sizeof(buf));
    printf("%s%s\n", prefixe, buf);
}

/* Lit le plateau et le publie pour le tableau de bord. */
static plateau_t lire_plateau(void)
{
    plateau_t p = plateau_lire_stable();
    partie_set_plateau(p, hors_service);
    return p;
}

/* Appelée par le composant leds à chaque changement d'une LED. */
static void sur_changement_leds(bool verte, bool rouge)
{
    partie_set_leds(verte, rouge);
}

static void donner_indice(const question_t *q)
{
    if (indices_donnes >= NB_INDICES) {
        printf("Indice deja donne pour cette enigme.\n");
        partie_evenement(EVT_INDICE, "Indice déjà donné pour cette énigme");
        return;
    }
    const char *texte = q->indices[indices_donnes];
    indices_donnes++;
    printf("INDICE : %s\n", texte);
    partie_set_indice(texte, indices_donnes);
    partie_evenement(EVT_INDICE, "Indice envoyé aux joueurs");
    leds_indice();   /* signal visible par les joueurs */
}

/* Traite les commandes du maître du jeu reçues depuis le tableau de bord. */
static fin_t traiter_commandes(const question_t *q)
{
    fin_t fin = FIN_AUCUNE;
    commande_t cmd;
    while ((cmd = partie_lire_commande()) != CMD_AUCUNE) {
        printf("[Tableau de bord] commande : %s\n", partie_nom_commande(cmd));
        switch (cmd) {
        case CMD_INDICE:
            if (q != NULL) {
                donner_indice(q);
                fin = FIN_INDICE;
            }
            break;
        case CMD_REINITIALISER:
            if (q != NULL) {
                partie_evenement(EVT_COMMANDE, "Énigme réinitialisée par le maître du jeu");
                return FIN_REINITIALISER;
            }
            break;
        case CMD_SUIVANTE:
            if (q != NULL) {
                partie_evenement(EVT_COMMANDE, derniere_enigme
                                 ? "Énigme abandonnée : fin de la partie"
                                 : "Énigme passée par le maître du jeu");
                return FIN_SUIVANTE;
            }
            break;
        case CMD_NOUVELLE_PARTIE:
            partie_evenement(EVT_COMMANDE, "Partie recommencée par le maître du jeu");
            return FIN_NOUVELLE_PARTIE;
        default:
            break;
        }
    }
    return fin;
}

/* Attend que les pions soient exactement à la position voulue.
   Retourne FIN_AUCUNE quand la position est prête, ou la commande reçue. */
static fin_t attendre_position(const question_t *q)
{
    partie_set_phase(PHASE_PLACEMENT);
    afficher_plateau("Place les pions sur : ", q->depart);

    plateau_t precedent = (plateau_t)~q->depart;   /* force un premier affichage */
    for (;;) {
        fin_t fin = traiter_commandes(q);
        if (fin != FIN_AUCUNE && fin != FIN_INDICE) {
            return fin;
        }

        plateau_t p = lire_plateau();
        if (p == q->depart) {
            return FIN_AUCUNE;
        }
        if (p != precedent) {
            afficher_plateau("  Plateau actuel     : ", p);
            precedent = p;
        }
        vTaskDelay(pdMS_TO_TICKS(PERIODE_MS));
    }
}

/* Attend le coup du joueur : FIN_BONNE, FIN_MAUVAISE ou une commande. */
static fin_t jouer_question(const question_t *q)
{
    partie_set_phase(PHASE_ATTENTE_COUP);
    plateau_t precedent = q->depart;
    TickType_t dernier_changement = xTaskGetTickCount();

    for (;;) {
        fin_t fin = traiter_commandes(q);
        if (fin == FIN_INDICE) {
            /* L'indice a pris du temps (LEDs) : on ne compte pas ce temps
               dans les délais de 3 s / 5 s. */
            dernier_changement = xTaskGetTickCount();
        } else if (fin != FIN_AUCUNE) {
            return fin;
        }

        plateau_t p = lire_plateau();

        if (p != precedent) {
            afficher_plateau("  Plateau : ", p);
            precedent = p;
            dernier_changement = xTaskGetTickCount();
        }

        switch (quiz_evaluer(q, p)) {
        case COUP_BON:
            return FIN_BONNE;

        case COUP_DIFFERENT:
            if (xTaskGetTickCount() - dernier_changement
                    >= pdMS_TO_TICKS(DELAI_CONFIRMATION_MS)) {
                return FIN_MAUVAISE;
            }
            break;

        case COUP_INCOMPLET:
        default:
            /* Un pion a quitté les cases détectées sans réapparaître ailleurs :
               il a été posé sur une case sans reed (mauvaise réponse). */
            if (p != q->depart
                    && xTaskGetTickCount() - dernier_changement
                       >= pdMS_TO_TICKS(DELAI_PION_PERDU_MS)) {
                return FIN_MAUVAISE;
            }
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(PERIODE_MS));
    }
}

/* Joue une énigme jusqu'à ce qu'elle soit réussie, passée, ou que la
   partie soit recommencée. Retourne FIN_BONNE, FIN_SUIVANTE ou
   FIN_NOUVELLE_PARTIE. */
static fin_t jouer_enigme(size_t i)
{
    const question_t *q = &QUESTIONS[i];
    indices_donnes = 0;
    derniere_enigme = (i == NB_QUESTIONS - 1);
    partie_debut_enigme((int)i, q->texte, q->depart);
    partie_evenement(EVT_INFO, "Début de l'énigme");
    printf("\n%s\n", q->texte);

    for (;;) {
        fin_t fin = attendre_position(q);
        if (fin == FIN_AUCUNE) {
            printf("Position prete. A toi de jouer !\n");
            partie_evenement(EVT_INFO, "Position de départ placée");
            fin = jouer_question(q);
        }

        switch (fin) {
        case FIN_BONNE:
            printf("BONNE reponse ! (%s)\n", q->coup);
            partie_reussite();
            partie_set_phase(PHASE_BONNE);
            partie_evenement(EVT_BON, "Bon coup : %s — LED verte", q->coup);
            leds_bonne_reponse();
            return FIN_BONNE;

        case FIN_MAUVAISE: {
            char buf[64];
            plateau_formater(plateau_lire_stable(), buf, sizeof(buf));
            printf("Mauvaise reponse. Remets les pions et reessaie.\n");
            partie_set_phase(PHASE_MAUVAISE);
            partie_evenement(EVT_MAUVAIS, "Mauvais coup (plateau : %s) — LED rouge", buf);
            leds_mauvaise_reponse();
            break;   /* même énigme : on attend de nouveau la position de départ */
        }

        case FIN_REINITIALISER:
            leds_eteindre();
            break;   /* même énigme, depuis le début */

        case FIN_SUIVANTE:
        case FIN_NOUVELLE_PARTIE:
        default:
            leds_eteindre();
            return fin;
        }
    }
}

/* Fin de partie : on attend que le maître du jeu recommence, ou que les
   joueurs replacent la position de départ de l'énigme 1. */
static void attendre_nouvelle_partie(void)
{
    partie_set_phase(PHASE_TERMINEE);
    printf("Pour rejouer : place la position de depart de l'enigme 1 "
           "(ou bouton \"Nouvelle partie\").\n");
    for (;;) {
        if (traiter_commandes(NULL) == FIN_NOUVELLE_PARTIE) {
            return;
        }
        if (lire_plateau() == QUESTIONS[0].depart) {
            return;
        }
        vTaskDelay(pdMS_TO_TICKS(PERIODE_MS));
    }
}

void app_main(void)
{
    plateau_init();
    leds_init();
    partie_init((int)NB_QUESTIONS);
    leds_set_observateur(sur_changement_leds);

    leds_diagnostic();

    printf("Test des LEDs : verte puis rouge...\n");
    leds_test();

    hors_service = plateau_cases_hors_service();
    if (hors_service) {
        afficher_plateau("Cases hors service (non detectees) : ", hors_service);
    }

    /* Communication : Wi-Fi + mDNS + serveur Web (non bloquant). */
    reseau_demarrer();
    tableau_bord_demarrer();

    for (;;) {
        partie_nouvelle();
        printf("\n===== Nouvelle partie : %d enigmes =====\n", (int)NB_QUESTIONS);

        int score = 0;      /* énigmes réussies */
        int passees = 0;    /* énigmes passées ou abandonnées */
        bool recommencer = false;
        for (size_t i = 0; i < NB_QUESTIONS && !recommencer; i++) {
            switch (jouer_enigme(i)) {
            case FIN_BONNE:
                score++;
                break;
            case FIN_NOUVELLE_PARTIE:
                recommencer = true;
                break;
            default:
                passees++;          /* passée, ou abandonnée (dernière) */
                partie_passee();
                break;
            }
        }
        if (recommencer) {
            continue;
        }

        printf("\n===== Score : %d / %d reussie(s), %d passee(s) =====\n",
               score, (int)NB_QUESTIONS, passees);
        if (score == (int)NB_QUESTIONS) {
            partie_evenement(EVT_BON, "Partie terminée : %d / %d réussies — "
                             "ChatGPT est libéré !", score, (int)NB_QUESTIONS);
        } else {
            partie_evenement(EVT_INFO, "Partie terminée : %d réussie(s), "
                             "%d passée(s) sur %d", score, passees,
                             (int)NB_QUESTIONS);
        }
        partie_set_phase(PHASE_TERMINEE);
        if (score == (int)NB_QUESTIONS) {
            leds_victoire();
        }
        attendre_nouvelle_partie();
    }
}
