/*
 * Composant "reseau" : Wi-Fi (WPA2) et nom mDNS (damier.local).
 *
 * La connexion est gérée en arrière-plan par les événements de l'ESP-IDF :
 * le jeu fonctionne même si le Wi-Fi est absent ou perdu, et l'ESP32 se
 * reconnecte tout seul.
 */
#pragma once

#include <stdbool.h>

/* Démarre le Wi-Fi (mode choisi dans menuconfig) et mDNS. Non bloquant. */
void reseau_demarrer(void);

/* true quand l'ESP32 a une adresse IP (station) ou que son réseau est
   prêt (point d'accès). */
bool reseau_pret(void);
