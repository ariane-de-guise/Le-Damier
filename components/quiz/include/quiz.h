/*
 * Composant "quiz" : les questions et la vérification d'une réponse.
 * Aucun accès matériel ici : la logique se teste facilement.
 *
 * Une question = une position de départ + la position attendue après
 * le bon coup. La réponse est bonne quand TOUT le plateau correspond
 * exactement à la position attendue (y compris un pion capturé retiré).
 */
#pragma once

#include <stddef.h>
#include "plateau.h"

/* Indices que le maître du jeu peut envoyer depuis le tableau de bord
   (en plus de l'indice imprimé sur la feuille de l'énigme). */
#define NB_INDICES 1

typedef struct {
    const char *texte;    /* question affichée dans le moniteur série */
    const char *coup;     /* bon coup, affiché après la réponse (ex. "D4-C3") */
    plateau_t   depart;   /* pions à placer avant de jouer */
    plateau_t   arrivee;  /* pions attendus après le bon coup */
    const char *indices[NB_INDICES];
} question_t;

typedef enum {
    COUP_INCOMPLET,   /* aucun pion n'est encore arrivé sur une case libre */
    COUP_BON,         /* le plateau correspond à la position attendue */
    COUP_DIFFERENT,   /* un pion a été posé, mais pas la bonne position */
} resultat_coup_t;

extern const question_t QUESTIONS[];
extern const size_t NB_QUESTIONS;

resultat_coup_t quiz_evaluer(const question_t *q, plateau_t plateau);
