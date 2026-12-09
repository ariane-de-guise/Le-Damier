/*
 * Composant "tableau_bord" : serveur HTTP + WebSocket de l'ESP32.
 *
 * Communication dans les deux sens :
 *   ESP32 -> navigateur : l'état complet de la partie (JSON) est poussé par
 *                         WebSocket à chaque changement (pion, LED, énigme...).
 *   navigateur -> ESP32 : les boutons envoient une commande texte par le même
 *                         WebSocket ; elle est déposée dans la file de commandes
 *                         lue par la boucle du jeu.
 *
 * Mécanismes de protection : voir securite.c et les commentaires ci-dessous.
 */
#include "tableau_bord.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "esp_http_server.h"
#include "esp_log.h"
#include "partie.h"
#include "securite.h"

static const char *TAG = "tableau_bord";

#define NB_CLIENTS_WS      4
#define TAILLE_JSON        6144
#define TAILLE_COMMANDE    32
#define TAILLE_CORPS_LOGIN 128
#define TAILLE_HOTE        64

/* Fichiers de la page, intégrés au programme (voir CMakeLists.txt). */
extern const char index_html_start[] asm("_binary_index_html_start");
extern const char index_html_end[]   asm("_binary_index_html_end");
extern const char login_html_start[] asm("_binary_login_html_start");
extern const char login_html_end[]   asm("_binary_login_html_end");
extern const char app_js_start[]     asm("_binary_app_js_start");
extern const char app_js_end[]       asm("_binary_app_js_end");
extern const char style_css_start[]  asm("_binary_style_css_start");
extern const char style_css_end[]    asm("_binary_style_css_end");

typedef struct {
    int  fd;                       /* -1 = case libre */
    char jeton[TAILLE_JETON];      /* session qui a ouvert ce WebSocket */
} client_ws_t;

static httpd_handle_t serveur;
static client_ws_t clients[NB_CLIENTS_WS];
static volatile int nb_clients;
static volatile bool diffusion_en_attente;
static char json[TAILLE_JSON];     /* utilisé seulement dans la tâche HTTP */

/* ------------------------------------------------------------------ */
/* Outils                                                              */
/* ------------------------------------------------------------------ */

/* Lit le cookie "session". Retourne false s'il est absent ou mal formé. */
static bool lire_jeton(httpd_req_t *req, char jeton[TAILLE_JETON])
{
    size_t taille = TAILLE_JETON;
    if (httpd_req_get_cookie_val(req, "session", jeton, &taille) != ESP_OK) {
        jeton[0] = '\0';
        return false;
    }
    return true;
}

static bool session_ok(httpd_req_t *req)
{
    char jeton[TAILLE_JETON];
    return lire_jeton(req, jeton) && securite_session_valide(jeton);
}

/* En-tête Host nettoyé (lettres, chiffres, '.', '-', ':') ou "" s'il est
   absent ou suspect. */
static void lire_hote(httpd_req_t *req, char hote[TAILLE_HOTE])
{
    hote[0] = '\0';
    if (httpd_req_get_hdr_value_str(req, "Host", hote, TAILLE_HOTE) != ESP_OK) {
        hote[0] = '\0';
        return;
    }
    for (char *c = hote; *c; c++) {
        if (!isalnum((unsigned char)*c) && *c != '.' && *c != '-' && *c != ':') {
            hote[0] = '\0';
            return;
        }
    }
}

/* En-têtes de sécurité ajoutés à toutes les pages.
   csp doit rester valide jusqu'à l'envoi de la réponse. */
static void entetes_securite(httpd_req_t *req, char *csp, size_t taille_csp)
{
    char hote[TAILLE_HOTE];
    lire_hote(req, hote);
    /* Scripts, styles et WebSocket : seulement depuis l'ESP32 lui-même. */
    snprintf(csp, taille_csp,
             "default-src 'self'; connect-src 'self'%s%s; "
             "frame-ancestors 'none'; form-action 'self'; base-uri 'none'",
             hote[0] ? " ws://" : "", hote);
    httpd_resp_set_hdr(req, "Content-Security-Policy", csp);
    httpd_resp_set_hdr(req, "X-Frame-Options", "DENY");
    httpd_resp_set_hdr(req, "X-Content-Type-Options", "nosniff");
    httpd_resp_set_hdr(req, "Referrer-Policy", "no-referrer");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
}

static esp_err_t rediriger(httpd_req_t *req, const char *destination)
{
    httpd_resp_set_status(req, "303 See Other");
    httpd_resp_set_hdr(req, "Location", destination);
    return httpd_resp_send(req, NULL, 0);
}

/* ------------------------------------------------------------------ */
/* Fichiers statiques                                                  */
/* ------------------------------------------------------------------ */

typedef struct {
    const char *debut;
    const char *fin;
    const char *type;
    bool        protege;   /* session requise */
} fichier_t;

static const fichier_t FICHIER_INDEX = {
    index_html_start, index_html_end, "text/html; charset=utf-8", true };
static const fichier_t FICHIER_APP = {
    app_js_start, app_js_end, "application/javascript; charset=utf-8", true };
static const fichier_t FICHIER_STYLE = {
    style_css_start, style_css_end, "text/css; charset=utf-8", false };

static esp_err_t envoyer_fichier(httpd_req_t *req)
{
    const fichier_t *f = req->user_ctx;
    if (f->protege && !session_ok(req)) {
        return rediriger(req, "/login");
    }
    char csp[192];
    entetes_securite(req, csp, sizeof(csp));
    httpd_resp_set_type(req, f->type);
    return httpd_resp_send(req, f->debut, f->fin - f->debut);
}

static esp_err_t favicon(httpd_req_t *req)
{
    httpd_resp_set_status(req, "204 No Content");
    return httpd_resp_send(req, NULL, 0);
}

/* ------------------------------------------------------------------ */
/* Connexion / déconnexion                                             */
/* ------------------------------------------------------------------ */

#define MARQUEUR_MESSAGE "<!--MESSAGE-->"

/* Cherche le marqueur dans un fichier intégré (non terminé par '\0'). */
static const char *chercher(const char *debut, const char *fin, const char *motif)
{
    size_t n = strlen(motif);
    for (const char *p = debut; p + n <= fin; p++) {
        if (memcmp(p, motif, n) == 0) {
            return p;
        }
    }
    return NULL;
}

static esp_err_t page_login(httpd_req_t *req)
{
    if (session_ok(req)) {
        return rediriger(req, "/");
    }

    char message[96] = "";
    int blocage = securite_blocage_restant_s();
    if (blocage > 0) {
        snprintf(message, sizeof(message),
                 "<p class=\"erreur\">Trop d'essais. R&eacute;essaie dans %d s.</p>",
                 blocage);
    } else {
        char requete[16];
        if (httpd_req_get_url_query_str(req, requete, sizeof(requete)) == ESP_OK
                && strcmp(requete, "e=1") == 0) {
            snprintf(message, sizeof(message),
                     "<p class=\"erreur\">Mot de passe incorrect.</p>");
        }
    }

    char csp[192];
    entetes_securite(req, csp, sizeof(csp));
    httpd_resp_set_type(req, "text/html; charset=utf-8");

    /* La page est envoyée en 3 morceaux : avant le marqueur, le message,
       puis la suite. */
    const char *marqueur = chercher(login_html_start, login_html_end,
                                    MARQUEUR_MESSAGE);
    if (marqueur == NULL) {
        return httpd_resp_send(req, login_html_start, login_html_end - login_html_start);
    }
    const char *suite = marqueur + strlen(MARQUEUR_MESSAGE);
    httpd_resp_send_chunk(req, login_html_start, marqueur - login_html_start);
    /* Attention : un morceau de longueur 0 signifie « fin de la réponse »
       pour httpd_resp_send_chunk. On n'envoie le message que s'il existe. */
    if (message[0] != '\0') {
        httpd_resp_send_chunk(req, message, strlen(message));
    }
    httpd_resp_send_chunk(req, suite, login_html_end - suite);
    return httpd_resp_send_chunk(req, NULL, 0);
}

/* Décode une valeur de formulaire (application/x-www-form-urlencoded). */
static void decoder_url(char *texte)
{
    char *lu = texte, *ecrit = texte;
    while (*lu) {
        if (*lu == '+') {
            *ecrit++ = ' ';
            lu++;
        } else if (*lu == '%' && isxdigit((unsigned char)lu[1])
                   && isxdigit((unsigned char)lu[2])) {
            char hex[3] = { lu[1], lu[2], '\0' };
            *ecrit++ = (char)strtol(hex, NULL, 16);
            lu += 3;
        } else {
            *ecrit++ = *lu++;
        }
    }
    *ecrit = '\0';
}

static esp_err_t traiter_login(httpd_req_t *req)
{
    if (securite_blocage_restant_s() > 0) {
        return rediriger(req, "/login");
    }

    /* Corps limité : on refuse tout ce qui est trop gros. */
    if (req->content_len == 0 || req->content_len >= TAILLE_CORPS_LOGIN) {
        return rediriger(req, "/login?e=1");
    }
    char corps[TAILLE_CORPS_LOGIN];
    int recu = 0;
    while (recu < (int)req->content_len) {
        int n = httpd_req_recv(req, corps + recu, req->content_len - recu);
        if (n <= 0) {
            return ESP_FAIL;
        }
        recu += n;
    }
    corps[recu] = '\0';

    char essai[TAILLE_CORPS_LOGIN] = "";
    httpd_query_key_value(corps, "mot_de_passe", essai, sizeof(essai));
    decoder_url(essai);

    bool ok = securite_verifier_mot_de_passe(essai);
    memset(essai, 0, sizeof(essai));      /* ne pas laisser traîner en RAM */
    memset(corps, 0, sizeof(corps));
    if (!ok) {
        return rediriger(req, securite_blocage_restant_s() > 0 ? "/login" : "/login?e=1");
    }

    char jeton[TAILLE_JETON];
    securite_creer_session(jeton);

    /* HttpOnly : le JavaScript ne peut pas lire le jeton.
       SameSite=Strict : un autre site ne peut pas utiliser la session (CSRF). */
    char cookie[96];
    snprintf(cookie, sizeof(cookie),
             "session=%s; Path=/; HttpOnly; SameSite=Strict; Max-Age=28800", jeton);
    httpd_resp_set_hdr(req, "Set-Cookie", cookie);
    partie_evenement(EVT_INFO, "Maître du jeu connecté au tableau de bord");
    return rediriger(req, "/");
}

static esp_err_t traiter_logout(httpd_req_t *req)
{
    char jeton[TAILLE_JETON];
    if (lire_jeton(req, jeton)) {
        securite_fermer_session(jeton);
        /* Ferme aussi les WebSockets ouverts avec cette session. */
        for (int i = 0; i < NB_CLIENTS_WS; i++) {
            if (clients[i].fd >= 0 && strcmp(clients[i].jeton, jeton) == 0) {
                httpd_sess_trigger_close(serveur, clients[i].fd);
            }
        }
    }
    httpd_resp_set_hdr(req, "Set-Cookie",
                       "session=; Path=/; HttpOnly; SameSite=Strict; Max-Age=0");
    return rediriger(req, "/login");
}

/* ------------------------------------------------------------------ */
/* WebSocket                                                           */
/* ------------------------------------------------------------------ */

static void retirer_client(int fd)
{
    for (int i = 0; i < NB_CLIENTS_WS; i++) {
        if (clients[i].fd == fd) {
            clients[i].fd = -1;
            memset(clients[i].jeton, 0, TAILLE_JETON);
            nb_clients--;
            ESP_LOGI(TAG, "Tableau de bord deconnecte (socket %d)", fd);
        }
    }
}

static client_ws_t *trouver_client(int fd)
{
    for (int i = 0; i < NB_CLIENTS_WS; i++) {
        if (clients[i].fd == fd) {
            return &clients[i];
        }
    }
    return NULL;
}

/* Appelée AVANT d'accepter la connexion WebSocket : on refuse si la
   session n'est pas valide ou si la page vient d'un autre site
   (Cross-Site WebSocket Hijacking). */
static esp_err_t ws_avant_poignee(httpd_req_t *req)
{
    if (!session_ok(req)) {
        ESP_LOGW(TAG, "WebSocket refuse : pas de session valide");
        return ESP_FAIL;
    }
    char hote[TAILLE_HOTE], origine[TAILLE_HOTE + 8], attendu[TAILLE_HOTE + 8];
    lire_hote(req, hote);
    if (hote[0] == '\0'
            || httpd_req_get_hdr_value_str(req, "Origin", origine,
                                           sizeof(origine)) != ESP_OK) {
        ESP_LOGW(TAG, "WebSocket refuse : en-tete Host/Origin manquant");
        return ESP_FAIL;
    }
    snprintf(attendu, sizeof(attendu), "http://%s", hote);
    if (strcmp(origine, attendu) != 0) {
        ESP_LOGW(TAG, "WebSocket refuse : origine %s", origine);
        return ESP_FAIL;
    }
    return ESP_OK;
}

static void envoyer_texte(int fd, const char *texte, size_t longueur)
{
    httpd_ws_frame_t trame = {
        .final = true,
        .type = HTTPD_WS_TYPE_TEXT,
        .payload = (uint8_t *)texte,
        .len = longueur,
    };
    if (httpd_ws_send_frame_async(serveur, fd, &trame) != ESP_OK) {
        ESP_LOGW(TAG, "Envoi impossible au socket %d", fd);
    }
}

static void envoyer_etat(int fd)
{
    size_t n = partie_json(json, sizeof(json));
    if (n > 0) {
        envoyer_texte(fd, json, n);
    }
}

/* Appelée APRÈS la poignée de main : on enregistre le client. */
static esp_err_t ws_apres_poignee(httpd_req_t *req)
{
    int fd = httpd_req_to_sockfd(req);
    client_ws_t *libre = trouver_client(-1);
    if (libre == NULL) {
        ESP_LOGW(TAG, "Trop de tableaux de bord ouverts");
        return ESP_FAIL;
    }
    libre->fd = fd;
    lire_jeton(req, libre->jeton);
    nb_clients++;
    ESP_LOGI(TAG, "Tableau de bord connecte (socket %d)", fd);
    envoyer_etat(fd);
    return ESP_OK;
}

static void envoyer_reponse(int fd, const char *commande, bool ok)
{
    char reponse[96];
    int n = snprintf(reponse, sizeof(reponse),
                     "{\"type\":\"reponse\",\"commande\":\"%s\",\"ok\":%s}",
                     commande, ok ? "true" : "false");
    envoyer_texte(fd, reponse, n);
}

/* Message reçu d'un tableau de bord. */
static esp_err_t ws_message(httpd_req_t *req)
{
    if (req->method == HTTP_GET) {
        return ESP_OK;   /* poignée de main : déjà traitée */
    }

    httpd_ws_frame_t trame = { .type = HTTPD_WS_TYPE_TEXT };
    if (httpd_ws_recv_frame(req, &trame, 0) != ESP_OK) {
        return ESP_FAIL;
    }
    if (trame.type != HTTPD_WS_TYPE_TEXT || trame.len == 0
            || trame.len >= TAILLE_COMMANDE) {
        ESP_LOGW(TAG, "Message WebSocket refuse (type %d, %u octets)",
                 trame.type, (unsigned)trame.len);
        return trame.len >= TAILLE_COMMANDE ? ESP_FAIL : ESP_OK;
    }

    char texte[TAILLE_COMMANDE];
    trame.payload = (uint8_t *)texte;
    if (httpd_ws_recv_frame(req, &trame, sizeof(texte) - 1) != ESP_OK) {
        return ESP_FAIL;
    }
    texte[trame.len] = '\0';

    /* La session peut avoir expiré depuis l'ouverture du WebSocket. */
    int fd = httpd_req_to_sockfd(req);
    client_ws_t *client = trouver_client(fd);
    if (client == NULL || !securite_session_valide(client->jeton)) {
        ESP_LOGW(TAG, "Commande refusee : session expiree");
        return ESP_FAIL;   /* ferme le WebSocket */
    }

    if (strcmp(texte, "etat") == 0) {
        envoyer_etat(fd);
        return ESP_OK;
    }

    /* Liste blanche : toute autre commande est ignorée. */
    commande_t cmd = partie_commande_depuis_texte(texte);
    if (cmd == CMD_AUCUNE) {
        ESP_LOGW(TAG, "Commande inconnue ignoree");
        envoyer_reponse(fd, "inconnue", false);
        return ESP_OK;
    }
    bool ok = partie_envoyer_commande(cmd);
    ESP_LOGI(TAG, "Commande \"%s\" %s", partie_nom_commande(cmd),
             ok ? "transmise au jeu" : "refusee (file pleine)");
    envoyer_reponse(fd, partie_nom_commande(cmd), ok);
    return ESP_OK;
}

/* Exécuté dans la tâche HTTP : envoie l'état le plus récent à tous les
   tableaux de bord ouverts. */
static void travail_diffuser(void *arg)
{
    diffusion_en_attente = false;
    size_t n = partie_json(json, sizeof(json));
    if (n == 0) {
        ESP_LOGE(TAG, "Etat trop gros pour le tampon JSON");
        return;
    }
    for (int i = 0; i < NB_CLIENTS_WS; i++) {
        int fd = clients[i].fd;
        if (fd < 0) {
            continue;
        }
        if (httpd_ws_get_fd_info(serveur, fd) != HTTPD_WS_CLIENT_WEBSOCKET) {
            retirer_client(fd);
        } else if (!securite_session_valide(clients[i].jeton)) {
            httpd_sess_trigger_close(serveur, fd);   /* session expirée */
        } else {
            envoyer_texte(fd, json, n);
        }
    }
}

/* Observateur de la partie : appelé par la tâche du jeu à chaque
   changement. Une seule diffusion en attente à la fois : si plusieurs
   changements arrivent d'un coup, un seul message (le plus récent) part. */
static void diffuser(void)
{
    if (serveur == NULL || nb_clients <= 0 || diffusion_en_attente) {
        return;
    }
    diffusion_en_attente = true;
    if (httpd_queue_work(serveur, travail_diffuser, NULL) != ESP_OK) {
        diffusion_en_attente = false;
    }
}

static void sur_fermeture(httpd_handle_t hd, int fd)
{
    retirer_client(fd);
    close(fd);
}

/* ------------------------------------------------------------------ */
/* Démarrage                                                           */
/* ------------------------------------------------------------------ */

void tableau_bord_demarrer(void)
{
    for (int i = 0; i < NB_CLIENTS_WS; i++) {
        clients[i].fd = -1;
    }

    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.max_uri_handlers = 10;
    config.max_resp_headers = 12;
    config.max_open_sockets = 10;   /* LWIP_MAX_SOCKETS = 16, 3 réservés */
    config.stack_size = 6144;
    config.lru_purge_enable = true;
    config.close_fn = sur_fermeture;

    if (httpd_start(&serveur, &config) != ESP_OK) {
        ESP_LOGE(TAG, "Impossible de demarrer le serveur Web");
        serveur = NULL;
        return;
    }

    const httpd_uri_t routes[] = {
        { .uri = "/",            .method = HTTP_GET,  .handler = envoyer_fichier,
          .user_ctx = (void *)&FICHIER_INDEX },
        { .uri = "/app.js",      .method = HTTP_GET,  .handler = envoyer_fichier,
          .user_ctx = (void *)&FICHIER_APP },
        { .uri = "/style.css",   .method = HTTP_GET,  .handler = envoyer_fichier,
          .user_ctx = (void *)&FICHIER_STYLE },
        { .uri = "/favicon.ico", .method = HTTP_GET,  .handler = favicon },
        { .uri = "/login",       .method = HTTP_GET,  .handler = page_login },
        { .uri = "/login",       .method = HTTP_POST, .handler = traiter_login },
        { .uri = "/logout",      .method = HTTP_POST, .handler = traiter_logout },
        { .uri = "/ws",          .method = HTTP_GET,  .handler = ws_message,
          .is_websocket = true,
          .ws_pre_handshake_cb = ws_avant_poignee,
          .ws_post_handshake_cb = ws_apres_poignee },
    };
    for (size_t i = 0; i < sizeof(routes) / sizeof(routes[0]); i++) {
        httpd_register_uri_handler(serveur, &routes[i]);
    }

    partie_set_observateur(diffuser);
    ESP_LOGI(TAG, "Serveur Web demarre (port 80)");
}
