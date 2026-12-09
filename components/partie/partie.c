/*
 * Composant "partie" : état partagé, historique et file de commandes.
 */
#include "partie.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"

#define TAILLE_HISTORIQUE 20
#define TAILLE_TEXTE_EVT  96
#define TAILLE_FILE_CMD   4

typedef struct {
    int64_t    t_ms;     /* temps depuis le démarrage de l'ESP32 */
    type_evt_t type;
    int        enigme;   /* 1, 2, 3 (0 = aucune) */
    char       texte[TAILLE_TEXTE_EVT];
} evenement_t;

typedef struct {
    int         nb_enigmes;
    int         enigme;          /* indice 0.., -1 = aucune */
    const char *texte;
    plateau_t   depart;
    phase_t     phase;
    plateau_t   plateau;
    plateau_t   hors_service;
    bool        verte;
    bool        rouge;
    int         score;           /* énigmes réussies */
    int         passees;         /* énigmes passées ou abandonnées */
    int64_t     debut_partie_ms;
    int64_t     debut_enigme_ms;
    const char *indice;
    int         numero_indice;   /* nombre d'indices donnés pour l'énigme */

    evenement_t historique[TAILLE_HISTORIQUE];
    int         nb_evt;          /* nombre d'entrées valides */
    int         prochain_evt;    /* prochaine case à écrire (tampon circulaire) */
} etat_t;

static etat_t etat;
static SemaphoreHandle_t mutex;
static QueueHandle_t file_cmd;
static partie_observateur_t observateur;

static int64_t maintenant_ms(void)
{
    return esp_timer_get_time() / 1000;
}

static void verrouiller(void)   { xSemaphoreTake(mutex, portMAX_DELAY); }
static void deverrouiller(void) { xSemaphoreGive(mutex); }

static void notifier(void)
{
    if (observateur) {
        observateur();
    }
}

void partie_init(int nb_enigmes)
{
    mutex = xSemaphoreCreateMutex();
    file_cmd = xQueueCreate(TAILLE_FILE_CMD, sizeof(commande_t));
    memset(&etat, 0, sizeof(etat));
    etat.nb_enigmes = nb_enigmes;
    etat.enigme = -1;
    etat.phase = PHASE_DEMARRAGE;
}

void partie_set_observateur(partie_observateur_t fn)
{
    observateur = fn;
}

/* ------------------------------------------------------------------ */
/* Côté jeu                                                            */
/* ------------------------------------------------------------------ */

void partie_nouvelle(void)
{
    verrouiller();
    etat.score = 0;
    etat.passees = 0;
    etat.enigme = -1;
    etat.debut_partie_ms = maintenant_ms();
    etat.indice = NULL;
    etat.numero_indice = 0;
    deverrouiller();
    partie_evenement(EVT_INFO, "Nouvelle partie");
}

void partie_debut_enigme(int indice, const char *texte, plateau_t depart)
{
    verrouiller();
    etat.enigme = indice;
    etat.texte = texte;
    etat.depart = depart;
    etat.debut_enigme_ms = maintenant_ms();
    etat.indice = NULL;
    etat.numero_indice = 0;
    deverrouiller();
    notifier();
}

void partie_set_phase(phase_t phase)
{
    verrouiller();
    bool change = etat.phase != phase;
    etat.phase = phase;
    deverrouiller();
    if (change) {
        notifier();
    }
}

void partie_set_plateau(plateau_t p, plateau_t hors_service)
{
    verrouiller();
    bool change = etat.plateau != p || etat.hors_service != hors_service;
    etat.plateau = p;
    etat.hors_service = hors_service;
    deverrouiller();
    if (change) {
        notifier();
    }
}

void partie_set_leds(bool verte, bool rouge)
{
    verrouiller();
    bool change = etat.verte != verte || etat.rouge != rouge;
    etat.verte = verte;
    etat.rouge = rouge;
    deverrouiller();
    if (change) {
        notifier();
    }
}

void partie_reussite(void)
{
    verrouiller();
    etat.score++;
    deverrouiller();
    notifier();
}

void partie_passee(void)
{
    verrouiller();
    etat.passees++;
    deverrouiller();
    notifier();
}

void partie_set_indice(const char *texte, int numero)
{
    verrouiller();
    etat.indice = texte;
    etat.numero_indice = numero;
    deverrouiller();
    notifier();
}

void partie_evenement(type_evt_t type, const char *fmt, ...)
{
    verrouiller();
    evenement_t *e = &etat.historique[etat.prochain_evt];
    e->t_ms = maintenant_ms();
    e->type = type;
    e->enigme = etat.enigme + 1;

    va_list args;
    va_start(args, fmt);
    vsnprintf(e->texte, sizeof(e->texte), fmt, args);
    va_end(args);

    etat.prochain_evt = (etat.prochain_evt + 1) % TAILLE_HISTORIQUE;
    if (etat.nb_evt < TAILLE_HISTORIQUE) {
        etat.nb_evt++;
    }
    deverrouiller();
    notifier();
}

commande_t partie_lire_commande(void)
{
    commande_t cmd;
    if (file_cmd && xQueueReceive(file_cmd, &cmd, 0) == pdTRUE) {
        return cmd;
    }
    return CMD_AUCUNE;
}

/* ------------------------------------------------------------------ */
/* Côté tableau de bord                                                */
/* ------------------------------------------------------------------ */

static const char *NOMS_COMMANDES[] = {
    [CMD_AUCUNE]          = "aucune",
    [CMD_REINITIALISER]   = "reinitialiser",
    [CMD_SUIVANTE]        = "suivante",
    [CMD_INDICE]          = "indice",
    [CMD_NOUVELLE_PARTIE] = "nouvelle_partie",
};

const char *partie_nom_commande(commande_t cmd)
{
    if (cmd < 0 || cmd > CMD_NOUVELLE_PARTIE) {
        return "?";
    }
    return NOMS_COMMANDES[cmd];
}

/* Liste blanche : seules ces commandes exactes sont acceptées. */
commande_t partie_commande_depuis_texte(const char *texte)
{
    for (int c = CMD_REINITIALISER; c <= CMD_NOUVELLE_PARTIE; c++) {
        if (strcmp(texte, NOMS_COMMANDES[c]) == 0) {
            return (commande_t)c;
        }
    }
    return CMD_AUCUNE;
}

bool partie_envoyer_commande(commande_t cmd)
{
    if (cmd == CMD_AUCUNE || file_cmd == NULL) {
        return false;
    }
    return xQueueSend(file_cmd, &cmd, 0) == pdTRUE;
}

/* --- JSON ----------------------------------------------------------- */

typedef struct {
    char  *buf;
    size_t taille;
    size_t pos;
    bool   deborde;
} sortie_t;

static void ecrire(sortie_t *s, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));

static void ecrire(sortie_t *s, const char *fmt, ...)
{
    if (s->deborde) {
        return;
    }
    va_list args;
    va_start(args, fmt);
    int n = vsnprintf(s->buf + s->pos, s->taille - s->pos, fmt, args);
    va_end(args);
    if (n < 0 || (size_t)n >= s->taille - s->pos) {
        s->deborde = true;
        return;
    }
    s->pos += (size_t)n;
}

/* Écrit une chaîne JSON entre guillemets, caractères spéciaux échappés. */
static void ecrire_chaine(sortie_t *s, const char *texte)
{
    if (texte == NULL) {
        ecrire(s, "null");
        return;
    }
    ecrire(s, "\"");
    for (const unsigned char *c = (const unsigned char *)texte; *c; c++) {
        if (*c == '"' || *c == '\\') {
            ecrire(s, "\\%c", *c);
        } else if (*c == '<') {
            ecrire(s, "\\u003c");          /* jamais de balise HTML */
        } else if (*c < 0x20) {
            ecrire(s, "\\u%04x", *c);
        } else {
            ecrire(s, "%c", *c);
        }
    }
    ecrire(s, "\"");
}

static const char *nom_phase(phase_t p)
{
    switch (p) {
    case PHASE_PLACEMENT:    return "placement";
    case PHASE_ATTENTE_COUP: return "attente_coup";
    case PHASE_BONNE:        return "bonne";
    case PHASE_MAUVAISE:     return "mauvaise";
    case PHASE_TERMINEE:     return "terminee";
    case PHASE_DEMARRAGE:
    default:                 return "demarrage";
    }
}

static const char *nom_type(type_evt_t t)
{
    switch (t) {
    case EVT_BON:      return "bon";
    case EVT_MAUVAIS:  return "mauvais";
    case EVT_INDICE:   return "indice";
    case EVT_COMMANDE: return "commande";
    case EVT_INFO:
    default:           return "info";
    }
}

size_t partie_json(char *buf, size_t taille)
{
    sortie_t s = { .buf = buf, .taille = taille };

    verrouiller();
    ecrire(&s, "{\"type\":\"etat\",\"maintenant\":%lld",
           (long long)maintenant_ms());
    ecrire(&s, ",\"enigme\":%d,\"nb_enigmes\":%d",
           etat.enigme + 1, etat.nb_enigmes);
    ecrire(&s, ",\"texte\":");
    ecrire_chaine(&s, etat.texte);
    ecrire(&s, ",\"phase\":\"%s\"", nom_phase(etat.phase));
    ecrire(&s, ",\"plateau\":%u,\"depart\":%u,\"hors_service\":%u",
           etat.plateau, etat.depart, etat.hors_service);
    ecrire(&s, ",\"verte\":%s,\"rouge\":%s",
           etat.verte ? "true" : "false", etat.rouge ? "true" : "false");
    ecrire(&s, ",\"score\":%d,\"passees\":%d", etat.score, etat.passees);
    ecrire(&s, ",\"debut_partie\":%lld,\"debut_enigme\":%lld",
           (long long)etat.debut_partie_ms, (long long)etat.debut_enigme_ms);
    ecrire(&s, ",\"indice\":");
    ecrire_chaine(&s, etat.indice);
    ecrire(&s, ",\"numero_indice\":%d", etat.numero_indice);

    /* Historique, du plus ancien au plus récent. */
    ecrire(&s, ",\"historique\":[");
    int debut = (etat.prochain_evt - etat.nb_evt + TAILLE_HISTORIQUE)
                % TAILLE_HISTORIQUE;
    for (int i = 0; i < etat.nb_evt; i++) {
        const evenement_t *e = &etat.historique[(debut + i) % TAILLE_HISTORIQUE];
        ecrire(&s, "%s{\"t\":%lld,\"type\":\"%s\",\"enigme\":%d,\"texte\":",
               i ? "," : "", (long long)e->t_ms, nom_type(e->type), e->enigme);
        ecrire_chaine(&s, e->texte);
        ecrire(&s, "}");
    }
    ecrire(&s, "]}");
    deverrouiller();

    return s.deborde ? 0 : s.pos;
}
