/*
 * Les questions du quiz.
 *
 * Pour modifier une question : change le texte, le coup, et les cases
 * de "depart" et "arrivee" avec BIT_CASE(CASE_xx) reliés par |.
 *
 * "indices" : un seul indice par énigme, envoyé par le maître du jeu
 * (bouton « Envoyer un indice » du tableau de bord).
 *
 * Les 3 questions s'enchaînent : la position d'arrivée d'une question
 * est la position de départ de la suivante.
 */
#include "quiz.h"

#define P(c) BIT_CASE(CASE_##c)

const question_t QUESTIONS[] = {
    {
        /* D1 avance en C2 */
        .texte   = "Question 1 : trouve le bon coup.",
        .coup    = "D1-C2",
        .depart  = P(B1) | P(D1) | P(C4) | P(A4),
        .arrivee = P(B1) | P(C2) | P(C4) | P(A4),
        .indices = {
            "Mystere s'appelle elle-même AVANT d'écrire sa lettre : "
            "c'est le dernier appel qui écrit en premier.",
        },
    },
    {
        /* A4 avance en B3 */
        .texte   = "Question 2 : trouve le bon coup.",
        .coup    = "A4-B3",
        .depart  = P(B1) | P(C2) | P(C4) | P(A4),
        .arrivee = P(B1) | P(C2) | P(C4) | P(B3),
        .indices = {
            "« .indice.cache » : l'élément doit avoir les DEUX classes. "
            "Un seul <p> les a.",
        },
    },
    {
        /* C2 saute par-dessus B3 et arrive en A4 : B3 est capturé (retiré) */
        .texte   = "Question 3 : trouve le bon coup.",
        .coup    = "C2-A4 (prise en B3)",
        .depart  = P(B1) | P(C2) | P(C4) | P(B3),
        .arrivee = P(B1) | P(C4) | P(A4),
        .indices = {
            "-DDEPART='\"C2\"' définit DEPART avant le #ifndef : "
            "\"A1\" n'est jamais utilisé.",
        },
    },
};

const size_t NB_QUESTIONS = sizeof(QUESTIONS) / sizeof(QUESTIONS[0]);
