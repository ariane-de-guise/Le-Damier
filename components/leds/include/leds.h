/*
 * Composant "leds" : LED verte (bonne réponse) et LED rouge (mauvaise).
 */
#pragma once

#include <stdbool.h>

/* Fonction appelée à chaque changement d'une LED (pour le tableau de bord). */
typedef void (*leds_observateur_t)(bool verte, bool rouge);

void leds_init(void);

void leds_set_observateur(leds_observateur_t fn);

/* Allume la verte 2 secondes. */
void leds_bonne_reponse(void);

/* Allume la rouge 2 secondes. */
void leds_mauvaise_reponse(void);

/* Fait clignoter la verte 5 fois (quiz réussi au complet). */
void leds_victoire(void);

/* Signal d'indice : verte et rouge en alternance, 3 fois
   ("ChatGPT a quelque chose à dire"). */
void leds_indice(void);

void leds_eteindre(void);

/* Test au démarrage : verte 1 s, puis rouge 1 s. */
void leds_test(void);

/* Vérifie le câblage des LEDs par mesure de tension et affiche le
   résultat dans le moniteur série. */
void leds_diagnostic(void);
