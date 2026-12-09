/*
 * Composant "plateau" : partie matérielle (GPIO).
 *
 * Branchement de chaque reed : une patte -> sa broche, l'autre -> GND.
 * Broches 4 à 33 : pull-up interne.
 * Broches 34, 35, 36, 39 : pas de pull-up interne, résistance 10k vers 3,3 V.
 * Pion présent (aimant) = contact fermé = niveau 0.
 *
 * Seules 8 cases ont un reed. Par rapport au schéma de câblage, les
 * chiffres sont inversés (A1 du schéma = A4 de la boîte, B2 = B3, etc.).
 */
#include "plateau.h"

#include <stdbool.h>
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define LECTURES_IDENTIQUES 3
#define ESPACEMENT_MS       10

/* Broche de chaque case, nommée comme sur la boîte.
   GPIO_NUM_NC = case sans reed. */
static const gpio_num_t BROCHES[PLATEAU_NB_CASES] = {
    [CASE_A1] = GPIO_NUM_NC,
    [CASE_B1] = GPIO_NUM_NC,   /* reed brisé (était sur GPIO 27) */
    [CASE_C1] = GPIO_NUM_NC,
    [CASE_D1] = GPIO_NUM_33,
    [CASE_A2] = GPIO_NUM_23,
    [CASE_B2] = GPIO_NUM_NC,
    [CASE_C2] = GPIO_NUM_32,
    [CASE_D2] = GPIO_NUM_NC,
    [CASE_A3] = GPIO_NUM_NC,
    [CASE_B3] = GPIO_NUM_19,
    [CASE_C3] = GPIO_NUM_NC,
    [CASE_D3] = GPIO_NUM_22,
    [CASE_A4] = GPIO_NUM_4,
    [CASE_B4] = GPIO_NUM_NC,
    [CASE_C4] = GPIO_NUM_15,   /* GPIO 13 ne répond pas */
    [CASE_D4] = GPIO_NUM_NC,
};

/* Cases considérées comme toujours occupées par un pion (reed brisé
   sur une case où le pion ne bouge jamais pendant le quiz). */
#define CASES_TOUJOURS_OCCUPEES BIT_CASE(CASE_B1)

static bool sans_pullup_interne(gpio_num_t g)
{
    return g >= GPIO_NUM_34;   /* 34 à 39 : entrées seulement */
}

void plateau_init(void)
{
    uint64_t avec_pullup = 0;
    uint64_t sans_pullup = 0;

    for (int i = 0; i < PLATEAU_NB_CASES; i++) {
        gpio_num_t g = BROCHES[i];
        if (g == GPIO_NUM_NC) {
            continue;
        }
        if (sans_pullup_interne(g)) {
            sans_pullup |= (1ULL << g);
        } else {
            avec_pullup |= (1ULL << g);
        }
    }

    gpio_config_t config = {
        .pin_bit_mask = avec_pullup,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&config);

    config.pin_bit_mask = sans_pullup;
    config.pull_up_en = GPIO_PULLUP_DISABLE;   /* résistance 10k externe */
    gpio_config(&config);
}

plateau_t plateau_cases_hors_service(void)
{
    plateau_t p = 0;
    for (int i = 0; i < PLATEAU_NB_CASES; i++) {
        if (BROCHES[i] == GPIO_NUM_NC) {
            p |= BIT_CASE(i);
        }
    }
    return p & (plateau_t)~CASES_TOUJOURS_OCCUPEES;
}

plateau_t plateau_lire(void)
{
    plateau_t p = CASES_TOUJOURS_OCCUPEES;
    for (int i = 0; i < PLATEAU_NB_CASES; i++) {
        if (BROCHES[i] != GPIO_NUM_NC && gpio_get_level(BROCHES[i]) == 0) {
            p |= BIT_CASE(i);
        }
    }
    return p;
}

plateau_t plateau_lire_stable(void)
{
    plateau_t courant = plateau_lire();
    int identiques = 1;

    while (identiques < LECTURES_IDENTIQUES) {
        vTaskDelay(pdMS_TO_TICKS(ESPACEMENT_MS));
        plateau_t lu = plateau_lire();
        if (lu == courant) {
            identiques++;
        } else {
            courant = lu;
            identiques = 1;
        }
    }
    return courant;
}
