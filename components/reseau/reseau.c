/*
 * Composant "reseau" : Wi-Fi + mDNS.
 *
 * Sécurité :
 *   - Station : l'ESP32 refuse les réseaux ouverts, WEP et WPA1
 *     (seuil d'authentification WPA2-PSK minimum).
 *   - Point d'accès : réseau WPA2-PSK, 4 appareils maximum.
 *   - PMF (Protected Management Frames) activé quand le routeur le permet :
 *     protège contre les fausses trames de déconnexion.
 */
#include "reseau.h"

#include <string.h>
#include <stdio.h>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "mdns.h"
#include "nvs_flash.h"
#include "sdkconfig.h"

static const char *TAG = "reseau";

static volatile bool pret;

static void afficher_adresse(const esp_ip4_addr_t *ip)
{
    printf("\n*** Tableau de bord : http://%s.local  (ou http://" IPSTR ") ***\n\n",
           CONFIG_DAMIER_NOM_HOTE, IP2STR(ip));
}

static int echecs;   /* tentatives ratées depuis la dernière connexion */

static const char *expliquer_raison(int raison)
{
    switch (raison) {
    case WIFI_REASON_NO_AP_FOUND:
        return "reseau introuvable (nom, 5 GHz ou partage de connexion inactif ?)";
    case WIFI_REASON_AUTH_FAIL:
    case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
    case WIFI_REASON_HANDSHAKE_TIMEOUT:
        return "mot de passe refuse";
    case WIFI_REASON_NO_AP_FOUND_W_COMPATIBLE_SECURITY:
    case WIFI_REASON_NO_AP_FOUND_IN_AUTHMODE_THRESHOLD:
        return "securite du reseau incompatible (WPA2 minimum)";
    case WIFI_REASON_ASSOC_LEAVE:
        return "deconnexion volontaire";
    default:
        return "voir esp_wifi_types_generic.h";
    }
}

static const char *nom_securite(wifi_auth_mode_t mode)
{
    switch (mode) {
    case WIFI_AUTH_OPEN:          return "ouvert";
    case WIFI_AUTH_WEP:           return "WEP";
    case WIFI_AUTH_WPA_PSK:       return "WPA";
    case WIFI_AUTH_WPA2_PSK:      return "WPA2";
    case WIFI_AUTH_WPA_WPA2_PSK:  return "WPA/WPA2";
    case WIFI_AUTH_WPA3_PSK:      return "WPA3";
    case WIFI_AUTH_WPA2_WPA3_PSK: return "WPA2/WPA3";
    case WIFI_AUTH_WPA2_ENTERPRISE: return "WPA2-Entreprise";
    default:                      return "autre";
    }
}

/* Affiche les réseaux 2,4 GHz que l'ESP32 voit (résultat du scan). */
static void afficher_reseaux_visibles(void)
{
    uint16_t nb = 20;
    wifi_ap_record_t reseaux[20];
    if (esp_wifi_scan_get_ap_records(&nb, reseaux) != ESP_OK) {
        return;
    }
    printf("\n--- Reseaux Wi-Fi visibles par l'ESP32 (2,4 GHz seulement) ---\n");
    if (nb == 0) {
        printf("  (aucun)\n");
    }
    for (int i = 0; i < nb; i++) {
        printf("  \"%s\"  canal %d  signal %d dBm  %s\n",
               (const char *)reseaux[i].ssid, reseaux[i].primary,
               reseaux[i].rssi, nom_securite(reseaux[i].authmode));
    }
    printf("Reseau cherche : \"%s\" (majuscules et espaces comptent)\n"
           "---------------------------------------------------------------\n\n",
           CONFIG_DAMIER_WIFI_SSID);
}

static void sur_evenement(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        ESP_LOGI(TAG, "Connexion au reseau \"%s\"...", CONFIG_DAMIER_WIFI_SSID);
        esp_wifi_connect();

    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        const wifi_event_sta_disconnected_t *d = data;
        pret = false;
        echecs++;
        ESP_LOGW(TAG, "Wi-Fi perdu (raison %d : %s), nouvelle tentative...",
                 d->reason, expliquer_raison(d->reason));
        /* Réseau introuvable : toutes les 5 tentatives, on affiche les
           réseaux que l'ESP32 voit vraiment (aide au diagnostic). */
        if (d->reason == WIFI_REASON_NO_AP_FOUND && echecs % 5 == 1) {
            if (esp_wifi_scan_start(NULL, false) == ESP_OK) {
                return;   /* on se reconnecte à la fin du scan */
            }
        }
        esp_wifi_connect();

    } else if (base == WIFI_EVENT && id == WIFI_EVENT_SCAN_DONE) {
        afficher_reseaux_visibles();
        esp_wifi_connect();

    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *e = data;
        pret = true;
        echecs = 0;
        afficher_adresse(&e->ip_info.ip);

    } else if (base == WIFI_EVENT && id == WIFI_EVENT_AP_START) {
        esp_netif_ip_info_t info;
        esp_netif_get_ip_info(esp_netif_get_handle_from_ifkey("WIFI_AP_DEF"), &info);
        pret = true;
        ESP_LOGI(TAG, "Reseau \"%s\" cree (WPA2)", CONFIG_DAMIER_WIFI_SSID);
        afficher_adresse(&info.ip);

    } else if (base == WIFI_EVENT && id == WIFI_EVENT_AP_STACONNECTED) {
        ESP_LOGI(TAG, "Un appareil s'est connecte au reseau du damier");
    }
}

static void demarrer_mdns(void)
{
    esp_err_t err = mdns_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "mDNS : erreur %s", esp_err_to_name(err));
        return;
    }
    mdns_hostname_set(CONFIG_DAMIER_NOM_HOTE);
    mdns_instance_name_set("Damier ChatGPT");
    mdns_service_add("Damier ChatGPT", "_http", "_tcp", 80, NULL, 0);
}

static void copier(uint8_t *dest, size_t taille, const char *src)
{
    memset(dest, 0, taille);
    strncpy((char *)dest, src, taille - 1);
}

void reseau_demarrer(void)
{
    /* Le Wi-Fi a besoin de la NVS pour sa calibration radio. */
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));  /* rien en flash */

    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                               sur_evenement, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                               sur_evenement, NULL));

    wifi_config_t wc = { 0 };

#if CONFIG_DAMIER_WIFI_POINT_ACCES
    esp_netif_create_default_wifi_ap();
    copier(wc.ap.ssid, sizeof(wc.ap.ssid), CONFIG_DAMIER_WIFI_SSID);
    copier(wc.ap.password, sizeof(wc.ap.password), CONFIG_DAMIER_WIFI_MOT_DE_PASSE);
    wc.ap.ssid_len = strlen(CONFIG_DAMIER_WIFI_SSID);
    wc.ap.channel = 6;
    wc.ap.max_connection = 4;
    wc.ap.authmode = WIFI_AUTH_WPA2_PSK;
    wc.ap.pmf_cfg.capable = true;
    if (strlen(CONFIG_DAMIER_WIFI_MOT_DE_PASSE) < 8) {
        ESP_LOGE(TAG, "Mot de passe Wi-Fi trop court (8 caracteres minimum) : "
                      "Wi-Fi desactive.");
        return;
    }
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_AP));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &wc));
#else
    esp_netif_create_default_wifi_sta();
    copier(wc.sta.ssid, sizeof(wc.sta.ssid), CONFIG_DAMIER_WIFI_SSID);
    copier(wc.sta.password, sizeof(wc.sta.password), CONFIG_DAMIER_WIFI_MOT_DE_PASSE);
    wc.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;   /* minimum accepté */
    wc.sta.pmf_cfg.capable = true;
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wc));
#endif

    ESP_ERROR_CHECK(esp_wifi_start());
    demarrer_mdns();
}

bool reseau_pret(void)
{
    return pret;
}
