# Damier quiz ESP32

Plateau 4 x 4, 8 cases détectées par des reed switches.
LED verte = bonne réponse, LED rouge = mauvaise.

**Remise 2 :** l'ESP32 se connecte au Wi-Fi (WPA2) et héberge lui-même le
tableau de bord du maître du jeu à l'adresse **http://damier.local**
(mot de passe requis). Communication dans les deux sens par WebSocket :

- ESP32 -> page : énigme en cours, plateau en direct, état des LEDs,
  historique des coups, score (réussies et passées), chronomètre et
  énoncé de l'énigme en cours (en bas de la page).
- page -> ESP32 : réinitialiser l'énigme, passer à l'énigme suivante
  (« Abandonner » à la dernière énigme),
  envoyer un indice, un seul par énigme (les LEDs clignotent en alternance et le texte de
  l'indice s'affiche pour que le maître du jeu le lise aux joueurs),
  nouvelle partie.

Le jeu fonctionne aussi sans Wi-Fi, exactement comme à la remise 1.

## Structure

```
damier/
├── CMakeLists.txt              projet ESP-IDF
├── main/
│   ├── CMakeLists.txt
│   └── main.c                  déroulement du quiz
└── components/
    ├── plateau/                lecture des reeds (GPIO + anti-rebond)
    │   ├── include/plateau.h
    │   ├── plateau.c           partie matérielle
    │   └── plateau_noms.c      noms des cases, affichage
    ├── leds/                   LED verte et rouge
    │   ├── include/leds.h
    │   └── leds.c
    ├── quiz/                   questions + vérification (sans matériel)
    │   ├── include/quiz.h
    │   ├── quiz.c
    │   └── questions.c         <- modifier les questions et indices ici
    ├── partie/                 état partagé jeu <-> Web (mutex), historique,
    │                           file de commandes, sérialisation JSON
    ├── reseau/                 Wi-Fi WPA2 (station ou point d'accès) + mDNS
    │   └── idf_component.yml   dépendance espressif/mdns (téléchargée par idf.py)
    └── tableau_bord/           serveur HTTP + WebSocket
        ├── tableau_bord.c      routes, WebSocket, diffusion de l'état
        ├── securite.c          mot de passe, sessions, anti force brute
        └── web/                index.html, app.js, style.css, login.html
                                (intégrés dans le programme à la compilation)
```

`main/Kconfig.projbuild` : options Wi-Fi et mot de passe (menuconfig).

## Branchement

Noms des cases tels qu'écrits sur la boîte, vue du dessus. Seules ces
8 cases ont un reed (les chiffres sont inversés par rapport au schéma
de câblage : A1 du schéma = A4 de la boîte, B2 = B3, etc.).

| Case | GPIO | | Case | GPIO |
|------|------|-|------|------|
| A4   | 4    | | A2   | 23   |
| C4   | 15   | | C2   | 32   |
| B3   | 19   | | B1   | -  * |
| D3   | 22   | | D1   | 33   |

\* B1 : reed brisé. Le programme considère qu'il y a toujours un pion
sur B1 (le pion de B1 ne bouge dans aucune question).

Chaque reed : une patte sur sa broche, l'autre sur GND.

LED verte : GPIO 25 -> patte longue, patte courte -> 220 ohms -> GND.
LED rouge : GPIO 26 -> patte longue, patte courte -> 220 ohms -> GND.

## Configurer le Wi-Fi et le mot de passe

```
idf.py menuconfig
```

Menu **Damier - Wi-Fi et tableau de bord** :

| Option | Défaut | Rôle |
|--------|--------|------|
| Mode Wi-Fi | Station | Station = rejoindre le réseau de la salle ; Point d'accès = l'ESP32 crée son propre réseau |
| SSID | `Damier-ChatGPT` | réseau à rejoindre (ou à créer) |
| Mot de passe Wi-Fi | `libere-moi` | WPA2, 8 caractères minimum |
| Nom mDNS | `damier` | adresse `http://damier.local` |
| Mot de passe du tableau de bord | `maitre-du-jeu` | demandé à la connexion |

Le réseau doit être en WPA2/WPA3-Personnel (un partage de connexion de
cellulaire fonctionne). Les réseaux d'école en WPA2-Entreprise ne
fonctionnent pas : utiliser alors le mode Point d'accès.

Au démarrage, le moniteur série affiche l'adresse :
`*** Tableau de bord : http://damier.local  (ou http://192.168.x.x) ***`

## Compiler et téléverser

```
idf.py set-target esp32
idf.py build
idf.py -p COMx flash monitor
```

La première compilation télécharge le composant `espressif/mdns`
(connexion Internet requise) dans `managed_components/`.

(Avec l'extension ESP-IDF de VS Code : boutons Build, Flash, Monitor.)

## Questions

| # | Départ          | Bon coup              | Arrivée         |
|---|-----------------|-----------------------|-----------------|
| 1 | B1 D1 C4 A4     | D1-C2                 | B1 C2 C4 A4     |
| 2 | B1 C2 C4 A4     | A4-B3                 | B1 C2 C4 B3     |
| 3 | B1 C2 C4 B3     | C2-A4 (prise de B3)   | B1 C4 A4        |

La réponse est bonne quand tout le plateau correspond à la position
d'arrivée. Pour la prise, il faut retirer le pion B3 : on a 3 secondes
après avoir posé le pion en A4.

Si un pion disparaît du plateau pendant 5 secondes (posé sur une case
sans reed, ou gardé dans la main), la réponse est comptée mauvaise.

Après une mauvaise réponse (LED rouge), on remet les pions sur la
position de départ de la même question et on réessaie, jusqu'à trouver
le bon coup. Si le maître du jeu passe une énigme depuis le tableau de
bord (ou l'abandonne à la dernière), elle compte comme « passée » dans
le score final (ex. : 2 réussies, 1 passée). La LED verte clignote
seulement pour 3 / 3 réussies.

À la fin, une nouvelle partie commence quand on replace la position de
départ de l'énigme 1, ou avec le bouton « Nouvelle partie ».

## Sécurité (résumé)

| Risque | Protection |
|--------|------------|
| Écoute / intrusion sur le Wi-Fi | WPA2 obligatoire (réseaux ouverts, WEP, WPA1 refusés), PMF activé |
| Un joueur ouvre le tableau de bord (solutions, commandes) | mot de passe, session par jeton aléatoire de 128 bits (générateur matériel), cookie `HttpOnly` + `SameSite=Strict`, expiration 8 h, déconnexion |
| Deviner le mot de passe | 5 échecs -> blocage 60 s ; comparaison en temps constant |
| Un autre site pilote le damier (CSRF / détournement de WebSocket) | cookie `SameSite=Strict`, vérification de l'en-tête `Origin` avant la poignée de main WebSocket |
| Commandes ou messages malveillants | liste blanche de 4 commandes, taille maximale (32 o pour WebSocket, 128 o pour la connexion), JSON échappé, affichage avec `textContent` |
| Injection de script dans la page | `Content-Security-Policy` (scripts seulement depuis l'ESP32), `X-Frame-Options: DENY`, `nosniff` |
| Trop de connexions | 4 tableaux de bord max., purge des connexions inactives |

Limite connue : le site est en HTTP (pas HTTPS), le mot de passe passe
donc en clair sur le Wi-Fi ; il est protégé par le chiffrement WPA2 du
réseau, mais pas contre une personne déjà connectée au même réseau.
