/*
 * Sécurité du tableau de bord (usage interne au composant).
 *
 *   - Mot de passe vérifié en temps constant.
 *   - Anti force brute : 5 échecs -> connexion bloquée 60 secondes.
 *   - Sessions : jeton aléatoire de 128 bits (générateur matériel de
 *     l'ESP32), expire après 8 heures, 4 sessions maximum.
 *
 * Toutes ces fonctions sont appelées depuis la tâche du serveur HTTP
 * seulement : pas besoin de mutex.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>

#define TAILLE_JETON 33   /* 32 caractères hexadécimaux + '\0' */

/* Secondes de blocage restantes (0 = connexion permise). */
int  securite_blocage_restant_s(void);

/* Vérifie le mot de passe et compte les échecs. */
bool securite_verifier_mot_de_passe(const char *essai);

/* Crée une session ; écrit son jeton dans jeton. */
void securite_creer_session(char jeton[TAILLE_JETON]);

/* true si le jeton correspond à une session active et non expirée. */
bool securite_session_valide(const char *jeton);

void securite_fermer_session(const char *jeton);
