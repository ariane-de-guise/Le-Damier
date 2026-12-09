#include "quiz.h"

resultat_coup_t quiz_evaluer(const question_t *q, plateau_t plateau)
{
    if (plateau == q->arrivee) {
        return COUP_BON;
    }

    /* Pions posés sur des cases qui étaient vides au départ. */
    plateau_t nouveaux = plateau & (plateau_t)~q->depart;

    /* Rien de nouveau : le joueur tient encore son pion dans la main,
       ou il a seulement retiré un pion. On attend. */
    if (nouveaux == 0) {
        return COUP_INCOMPLET;
    }
    return COUP_DIFFERENT;
}
