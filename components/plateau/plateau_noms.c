/*
 * Composant "plateau" : noms des cases et affichage (aucun accès matériel).
 */
#include "plateau.h"

#include <stdio.h>

static const char *NOMS[PLATEAU_NB_CASES] = {
    "A1", "B1", "C1", "D1",
    "A2", "B2", "C2", "D2",
    "A3", "B3", "C3", "D3",
    "A4", "B4", "C4", "D4",
};

const char *plateau_nom_case(int indice)
{
    if (indice < 0 || indice >= PLATEAU_NB_CASES) {
        return "??";
    }
    return NOMS[indice];
}

void plateau_formater(plateau_t p, char *buf, size_t taille)
{
    if (taille == 0) {
        return;
    }
    buf[0] = '\0';

    size_t pos = 0;
    for (int i = 0; i < PLATEAU_NB_CASES; i++) {
        if (p & BIT_CASE(i)) {
            int n = snprintf(buf + pos, taille - pos, "%s%s",
                             pos ? " " : "", NOMS[i]);
            if (n < 0 || (size_t)n >= taille - pos) {
                return;
            }
            pos += (size_t)n;
        }
    }
    if (pos == 0) {
        snprintf(buf, taille, "(aucun pion)");
    }
}
