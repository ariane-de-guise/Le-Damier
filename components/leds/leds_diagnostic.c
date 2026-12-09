/*
 * Diagnostic du câblage des LEDs, sans toucher aux fils.
 *
 * Pour chaque broche de LED (25 et 26) :
 *
 *  1. Test de forçage : on met la broche à 1 puis à 0 et on relit.
 *     Si la valeur relue ne suit pas, quelque chose force la broche
 *     (caméra branchée, ou fil relié directement à GND ou à 3,3 V).
 *
 *  2. Mesure de tension : on passe la broche en entrée analogique avec
 *     une faible résistance de tirage vers 3,3 V. Un tout petit courant
 *     traverse alors la LED, sans l'allumer de façon visible.
 *       - LED + résistance bien reliées au GND : la tension se bloque à
 *         la tension de la LED, environ 1,5 à 2,6 V.
 *       - Circuit ouvert (LED à l'envers, résistance pas sur le rail
 *         GND, fil débranché) : la tension monte jusqu'à ~3,3 V.
 *       - Broche reliée directement au GND : ~0 V.
 *
 * Les tensions sont approximatives (ADC non calibré), mais les trois cas
 * sont très différents.
 */
#include "leds.h"

#include <stdio.h>
#include <stdbool.h>

#include "driver/gpio.h"
#include "driver/rtc_io.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_idf_version.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define NB_MESURES 16

#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 2, 0)
#define ATTENUATION ADC_ATTEN_DB_12
#else
#define ATTENUATION ADC_ATTEN_DB_11
#endif

typedef struct {
    gpio_num_t  broche;
    const char *nom;
} led_info_t;

static const led_info_t LEDS[] = {
    { GPIO_NUM_25, "LED verte (GPIO 25)" },
    { GPIO_NUM_26, "LED rouge (GPIO 26)" },
};

/* Retourne false si la broche ne suit pas ce qu'on lui impose. */
static bool tester_forcage(gpio_num_t broche, int *lu_a_1, int *lu_a_0)
{
    gpio_reset_pin(broche);
    gpio_set_direction(broche, GPIO_MODE_INPUT_OUTPUT);

    gpio_set_level(broche, 1);
    vTaskDelay(pdMS_TO_TICKS(5));
    *lu_a_1 = gpio_get_level(broche);

    gpio_set_level(broche, 0);
    vTaskDelay(pdMS_TO_TICKS(5));
    *lu_a_0 = gpio_get_level(broche);

    return *lu_a_1 == 1 && *lu_a_0 == 0;
}

/* Retourne la mesure brute moyenne (0 à 4095), ou -1 en cas d'erreur. */
static int mesurer_avec_tirage(gpio_num_t broche)
{
    adc_unit_t unite;
    adc_channel_t canal;
    if (adc_oneshot_io_to_channel(broche, &unite, &canal) != ESP_OK) {
        return -1;
    }

    adc_oneshot_unit_handle_t adc = NULL;
    adc_oneshot_unit_init_cfg_t cfg_unite = { .unit_id = unite };
    if (adc_oneshot_new_unit(&cfg_unite, &adc) != ESP_OK) {
        return -1;
    }

    adc_oneshot_chan_cfg_t cfg_canal = {
        .atten = ATTENUATION,
        .bitwidth = ADC_BITWIDTH_12,
    };
    int moyenne = -1;

    if (adc_oneshot_config_channel(adc, canal, &cfg_canal) == ESP_OK) {
        /* Tirage faible vers 3,3 V (activé après la config de l'ADC,
           qui le désactive). */
        rtc_gpio_pulldown_dis(broche);
        rtc_gpio_pullup_en(broche);
        vTaskDelay(pdMS_TO_TICKS(20));

        int somme = 0, n = 0;
        for (int i = 0; i < NB_MESURES; i++) {
            int brut = 0;
            if (adc_oneshot_read(adc, canal, &brut) == ESP_OK) {
                somme += brut;
                n++;
            }
            vTaskDelay(pdMS_TO_TICKS(2));
        }
        if (n > 0) {
            moyenne = somme / n;
        }
        rtc_gpio_pullup_dis(broche);
    }

    adc_oneshot_del_unit(adc);
    rtc_gpio_deinit(broche);
    return moyenne;
}

void leds_diagnostic(void)
{
    printf("\n===== Diagnostic des LEDs =====\n");

    for (size_t i = 0; i < sizeof(LEDS) / sizeof(LEDS[0]); i++) {
        const led_info_t *led = &LEDS[i];
        int lu1 = -1, lu0 = -1;

        printf("\n%s\n", led->nom);

        if (!tester_forcage(led->broche, &lu1, &lu0)) {
            printf("  Forcage : ECHEC (impose 1 -> lu %d, impose 0 -> lu %d)\n",
                   lu1, lu0);
            printf("  => Quelque chose force la broche : camera branchee,\n"
                   "     ou fil relie directement a GND / 3.3V.\n");
            continue;
        }
        printf("  Forcage : ok\n");

        int brut = mesurer_avec_tirage(led->broche);
        if (brut < 0) {
            printf("  Mesure  : impossible (erreur ADC)\n");
            continue;
        }
        int mv = brut * 3300 / 4095;   /* approximatif */
        printf("  Mesure  : %d / 4095 (environ %d mV)\n", brut, mv);

        if (brut >= 3800) {
            printf("  => CIRCUIT OUVERT : le courant ne passe pas.\n"
                   "     LED a l'envers, resistance pas sur le rail GND,\n"
                   "     ou fil debranche.\n");
        } else if (brut <= 150) {
            printf("  => COURT-CIRCUIT : la broche est reliee directement\n"
                   "     au GND (sans LED ni resistance).\n");
        } else {
            printf("  => LED DETECTEE : le cablage semble correct.\n");
        }
    }

    printf("\n===============================\n");

    /* Remet les broches des LEDs en sortie, éteintes. */
    leds_init();
}
