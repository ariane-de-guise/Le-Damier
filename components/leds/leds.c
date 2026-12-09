/*
 * Composant "leds".
 *
 * Branchement : GPIO -> patte longue (+) de la LED,
 *               patte courte (-) -> résistance 220 ohms -> GND.
 */
#include "leds.h"

#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define LED_VERTE GPIO_NUM_25
#define LED_ROUGE GPIO_NUM_26

#define DUREE_REPONSE_MS 2000

static bool verte_allumee;
static bool rouge_allumee;
static leds_observateur_t observateur;

void leds_set_observateur(leds_observateur_t fn)
{
    observateur = fn;
}

/* Toute écriture sur une LED passe par ici : on garde l'état à jour et
   on prévient le tableau de bord. */
static void regler(gpio_num_t led, bool allumee)
{
    gpio_set_level(led, allumee ? 1 : 0);
    if (led == LED_VERTE) {
        verte_allumee = allumee;
    } else {
        rouge_allumee = allumee;
    }
    if (observateur) {
        observateur(verte_allumee, rouge_allumee);
    }
}

void leds_init(void)
{
    gpio_config_t config = {
        .pin_bit_mask = (1ULL << LED_VERTE) | (1ULL << LED_ROUGE),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&config);
    leds_eteindre();
}

void leds_eteindre(void)
{
    regler(LED_VERTE, false);
    regler(LED_ROUGE, false);
}

static void allumer_pendant(gpio_num_t led, int duree_ms)
{
    regler(led, true);
    vTaskDelay(pdMS_TO_TICKS(duree_ms));
    regler(led, false);
}

void leds_bonne_reponse(void)
{
    allumer_pendant(LED_VERTE, DUREE_REPONSE_MS);
}

void leds_mauvaise_reponse(void)
{
    allumer_pendant(LED_ROUGE, DUREE_REPONSE_MS);
}

void leds_test(void)
{
    allumer_pendant(LED_VERTE, 1000);
    allumer_pendant(LED_ROUGE, 1000);
}

void leds_victoire(void)
{
    for (int i = 0; i < 5; i++) {
        allumer_pendant(LED_VERTE, 200);
        vTaskDelay(pdMS_TO_TICKS(200));
    }
}

void leds_indice(void)
{
    for (int i = 0; i < 3; i++) {
        allumer_pendant(LED_VERTE, 250);
        allumer_pendant(LED_ROUGE, 250);
    }
}
