#include "securite.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "sdkconfig.h"

#define NB_SESSIONS        4
#define DUREE_SESSION_MS   (8LL * 60 * 60 * 1000)
#define ECHECS_MAX         5
#define BLOCAGE_MS         (60LL * 1000)

static const char *TAG = "securite";

typedef struct {
    bool    active;
    char    jeton[TAILLE_JETON];
    int64_t expire_ms;
} session_t;

static session_t sessions[NB_SESSIONS];
static int       echecs;
static int64_t   bloque_jusqu_a_ms;

static int64_t maintenant_ms(void)
{
    return esp_timer_get_time() / 1000;
}

/* Comparaison en temps constant : le temps de réponse ne révèle pas
   combien de caractères du début sont bons. */
static bool egal_temps_constant(const char *a, const char *b)
{
    size_t la = strlen(a);
    size_t lb = strlen(b);
    size_t n = la > lb ? la : lb;
    unsigned diff = (unsigned)(la ^ lb);
    for (size_t i = 0; i < n; i++) {
        unsigned char ca = i < la ? (unsigned char)a[i] : 0;
        unsigned char cb = i < lb ? (unsigned char)b[i] : 0;
        diff |= (unsigned)(ca ^ cb);
    }
    return diff == 0;
}

int securite_blocage_restant_s(void)
{
    int64_t reste = bloque_jusqu_a_ms - maintenant_ms();
    return reste > 0 ? (int)((reste + 999) / 1000) : 0;
}

bool securite_verifier_mot_de_passe(const char *essai)
{
    if (securite_blocage_restant_s() > 0) {
        return false;
    }
    if (egal_temps_constant(essai, CONFIG_DAMIER_MOT_DE_PASSE_WEB)) {
        echecs = 0;
        return true;
    }
    echecs++;
    ESP_LOGW(TAG, "Mot de passe incorrect (%d/%d)", echecs, ECHECS_MAX);
    if (echecs >= ECHECS_MAX) {
        echecs = 0;
        bloque_jusqu_a_ms = maintenant_ms() + BLOCAGE_MS;
        ESP_LOGW(TAG, "Trop d'essais : connexion bloquee 60 s");
    }
    return false;
}

void securite_creer_session(char jeton[TAILLE_JETON])
{
    uint8_t aleatoire[16];
    esp_fill_random(aleatoire, sizeof(aleatoire));   /* générateur matériel */
    for (int i = 0; i < 16; i++) {
        sprintf(&jeton[i * 2], "%02x", aleatoire[i]);
    }

    /* Une case libre ou expirée, sinon on remplace la plus ancienne. */
    int choix = 0;
    int64_t t = maintenant_ms();
    for (int i = 0; i < NB_SESSIONS; i++) {
        if (!sessions[i].active || sessions[i].expire_ms <= t) {
            choix = i;
            break;
        }
        if (sessions[i].expire_ms < sessions[choix].expire_ms) {
            choix = i;
        }
    }
    sessions[choix].active = true;
    sessions[choix].expire_ms = t + DUREE_SESSION_MS;
    memcpy(sessions[choix].jeton, jeton, TAILLE_JETON);
    ESP_LOGI(TAG, "Session ouverte (case %d)", choix);
}

bool securite_session_valide(const char *jeton)
{
    if (jeton == NULL || strlen(jeton) != TAILLE_JETON - 1) {
        return false;
    }
    int64_t t = maintenant_ms();
    bool trouve = false;
    for (int i = 0; i < NB_SESSIONS; i++) {
        if (sessions[i].active && sessions[i].expire_ms > t
                && egal_temps_constant(sessions[i].jeton, jeton)) {
            trouve = true;
        }
    }
    return trouve;
}

void securite_fermer_session(const char *jeton)
{
    for (int i = 0; i < NB_SESSIONS; i++) {
        if (sessions[i].active && egal_temps_constant(sessions[i].jeton, jeton)) {
            sessions[i].active = false;
            memset(sessions[i].jeton, 0, TAILLE_JETON);
            ESP_LOGI(TAG, "Session fermee (case %d)", i);
        }
    }
}
