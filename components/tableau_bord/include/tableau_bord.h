/*
 * Composant "tableau_bord" : site Web du maître du jeu, hébergé par l'ESP32.
 *
 *   GET  /           tableau de bord (session requise, sinon -> /login)
 *   GET  /login      page de connexion
 *   POST /login      vérifie le mot de passe, crée la session (cookie)
 *   POST /logout     ferme la session
 *   GET  /app.js     code de la page (session requise)
 *   GET  /style.css  style des pages
 *   GET  /ws         WebSocket (session requise) :
 *                      ESP32 -> page : {"type":"etat", ...} à chaque changement
 *                      page -> ESP32 : "reinitialiser" | "suivante" | "indice"
 *                                      | "nouvelle_partie" | "etat"
 */
#pragma once

/* Démarre le serveur HTTP (port 80) et s'abonne aux changements de la partie. */
void tableau_bord_demarrer(void);
