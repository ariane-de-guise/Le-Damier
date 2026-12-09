// Tableau de bord du damier : reçoit l'état de l'ESP32 par WebSocket et
// lui envoie les commandes du maître du jeu.
"use strict";

const NOMS_CASES = ["A1", "B1", "C1", "D1", "A2", "B2", "C2", "D2",
                    "A3", "B3", "C3", "D3", "A4", "B4", "C4", "D4"];

const PHASES = {
  demarrage:    { texte: "Démarrage...",           classe: "" },
  placement:    { texte: "Placement des pions...", classe: "" },
  attente_coup: { texte: "En attente du coup...",  classe: "" },
  bonne:        { texte: "Bon coup ! LED verte",   classe: "bonne" },
  mauvaise:     { texte: "Mauvais coup : LED rouge", classe: "mauvaise" },
  terminee:     { texte: "Partie terminée",        classe: "terminee" },
};

// Énoncés des 3 énigmes (les mêmes que sur les feuilles remises aux joueurs).
const ENIGMES = [
  {
    titre: "La récursivité",
    chatgpt: "« Pour me libérer, il faut savoir remonter le temps. Ce programme cache ton premier coup... mais à l'envers. »",
    question: "Que va afficher ce programme ? Le résultat est le coup à jouer sur le damier.",
    indice: "Indice : chaque appel de Mystere attend que l'appel suivant soit terminé avant d'afficher sa lettre.",
    fichiers: [
      { nom: "Enigme1.cs", code:
`using System;

class Programme
{
    static void Mystere(string s)
    {
        if (s.Length == 0)
            return;

        Mystere(s.Substring(1));
        Console.Write(s[0]);
    }

    static void Main()
    {
        Mystere("2C-1D");
    }
}` },
    ],
    reponse: "Ta réponse : déplace le pion de ___ vers ___.",
  },
  {
    titre: "Le DOM",
    chatgpt: "« J'ai caché ton deuxième coup dans une page Web. Parcours bien l'arbre du DOM... certains éléments ne sont pas ce qu'ils semblent être. »",
    question: "Quel message la fonction alert() va-t-elle afficher ? C'est ton prochain coup.",
    indice: "Indice : querySelector renvoie le premier élément qui correspond au sélecteur. lastElementChild donne le dernier enfant qui est un élément HTML.",
    fichiers: [
      { nom: "coffre.html", code:
`<div id="coffre">
  <p class="indice">C4</p>
  <p class="indice cache">A4</p>
  <p class="cache">D3</p>
  <span data-case="B3">D1</span>
</div>` },
      { nom: "coffre.js", code:
`const coffre = document.getElementById("coffre");

const depart = coffre
    .querySelector(".indice.cache")
    .textContent;

const arrivee = coffre
    .lastElementChild
    .dataset.case;

alert(depart + "-" + arrivee);` },
    ],
    reponse: "Ta réponse : déplace le pion de ___ vers ___.",
  },
  {
    titre: "GCC",
    chatgpt: "« Dernière épreuve. Le coup final se décide à la compilation... Lis bien la commande : c'est elle qui choisit ce que le programme va afficher. »",
    question: "Après cette commande, qu'affiche le programme ? Attention : c'est une prise !",
    indice: "Indice : l'option -D NOM=valeur de GCC fait la même chose qu'un #define NOM valeur placé au début du fichier.",
    fichiers: [
      { nom: "coup.c", code:
`#include <stdio.h>

#ifndef DEPART
#define DEPART "A1"
#endif
#define ARRIVEE "A4"

int main(void)
{
#ifdef PRISE
    printf("%s-%s (prise en %s)\\n", DEPART, ARRIVEE, PRISE);
#else
    printf("%s-%s\\n", DEPART, ARRIVEE);
#endif
    return 0;
}` },
      { nom: "terminal", code:
`$ gcc -Wall -DDEPART='"C2"' -DPRISE='"B3"' coup.c -o coup
$ ./coup
???` },
    ],
    reponse: "Ta réponse : saute de ___ à ___ et retire le pion de ___.",
  },
];

const ICONES = { info: "•", bon: "✓", mauvais: "✗", indice: "💡", commande: "⚙" };

const $ = (id) => document.getElementById(id);

let ws = null;
let etat = null;
let decalage = 0;          // Date.now() - horloge de l'ESP32 (ms)
let delaiReconnexion = 1000;

// ---------- Plateau ----------
const cases = [];
function construirePlateau() {
  const plateau = $("plateau");
  // Rangée 1 en haut, comme sur la maquette ; colonnes A à D.
  for (let rangee = 0; rangee < 4; rangee++) {
    for (let col = 0; col < 4; col++) {
      const i = rangee * 4 + col;
      const div = document.createElement("div");
      const foncee = (rangee + col) % 2 === 1;
      div.className = "case " + (foncee ? "foncee" : "pale");
      const nom = document.createElement("span");
      nom.className = "nom";
      nom.textContent = NOMS_CASES[i];
      div.appendChild(nom);
      plateau.appendChild(div);
      cases[i] = div;
    }
  }
}

function afficherPlateau(e) {
  const placement = e.phase === "placement";
  for (let i = 0; i < 16; i++) {
    const occupe = (e.plateau >> i) & 1;
    const attendu = (e.depart >> i) & 1;
    const ancien = cases[i].querySelector(".pion");
    if (ancien) ancien.remove();

    if (occupe) {
      const pion = document.createElement("div");
      pion.className = "pion";
      if (placement && !attendu) pion.classList.add("surplus"); // pion en trop
      cases[i].appendChild(pion);
    } else if (placement && attendu) {
      const fantome = document.createElement("div");
      fantome.className = "pion fantome";                       // pion à placer
      cases[i].appendChild(fantome);
    }
  }
}

// ---------- Temps ----------
function heureEsp(tMs) {
  const d = new Date(tMs + decalage);
  return [d.getHours(), d.getMinutes(), d.getSeconds()]
    .map((n) => String(n).padStart(2, "0")).join(":");
}

function formaterDuree(ms) {
  const s = Math.max(0, Math.floor(ms / 1000));
  const m = Math.floor(s / 60);
  return String(m).padStart(2, "0") + ":" + String(s % 60).padStart(2, "0");
}

function majChrono() {
  if (!etat || etat.enigme < 1) { $("chrono").textContent = "00:00"; return; }
  if (etat.phase === "terminee") {
    // Durée totale de la partie, figée à la fin.
    const fin = etat.historique.length ? etat.historique[etat.historique.length - 1].t : etat.maintenant;
    $("chrono").textContent = formaterDuree(fin - etat.debut_partie);
    return;
  }
  const maintenantEsp = Date.now() - decalage;
  $("chrono").textContent = formaterDuree(maintenantEsp - etat.debut_enigme);
}
setInterval(majChrono, 1000);

// ---------- Affichage de l'état ----------
function afficherEtat(e) {
  etat = e;
  decalage = Date.now() - e.maintenant;

  $("enigme-num").textContent = e.enigme > 0 ? e.enigme : "-";
  $("enigme-nb").textContent = e.nb_enigmes;
  $("score-nb").textContent = e.nb_enigmes;
  $("enigme-texte").textContent = e.texte || "En attente du début de la partie...";
  $("score").textContent = e.score;
  $("passees").textContent = e.passees;
  $("barre-reussies").style.width = (100 * e.score / e.nb_enigmes) + "%";
  $("barre-passees").style.width = (100 * e.passees / e.nb_enigmes) + "%";

  const phase = PHASES[e.phase] || PHASES.demarrage;
  $("phase").textContent = phase.texte;
  $("phase").className = "phase " + phase.classe;

  $("led-verte").classList.toggle("allumee", e.verte);
  $("led-rouge").classList.toggle("allumee", e.rouge);

  afficherPlateau(e);
  afficherHistorique(e.historique);

  majBoutons(e);
  afficherEnonce(e.enigme);

  const boite = $("indice-boite");
  if (e.indice) {
    $("indice-texte").textContent = e.indice;
    boite.classList.remove("cache");
  } else {
    boite.classList.add("cache");
  }
  majChrono();
}

// Boutons qui dépendent de l'état : un seul indice par énigme, et
// « Passer » devient « Abandonner » à la dernière énigme.
function majBoutons(e) {
  const enLigne = ws && ws.readyState === WebSocket.OPEN;
  const enJeu = e.enigme > 0 && e.phase !== "terminee";
  const derniere = e.enigme === e.nb_enigmes;

  const suivante = $("bouton-suivante");
  if (derniere) {
    suivante.textContent = "🏳 Abandonner l'énigme";
    suivante.dataset.confirmer = "Abandonner la dernière énigme ? La partie se termine et l'énigme compte comme passée.";
  } else {
    suivante.textContent = "⏭ Passer à l'énigme suivante";
    suivante.dataset.confirmer = "Passer à l'énigme suivante ? Elle comptera comme passée dans le score.";
  }

  const indice = $("bouton-indice");
  const indiceDonne = e.numero_indice >= 1;
  indice.textContent = indiceDonne ? "💡 Indice déjà envoyé" : "💡 Envoyer un indice";

  $("bouton-suivante").disabled = !enLigne || !enJeu;
  document.querySelector('[data-commande="reinitialiser"]').disabled = !enLigne || !enJeu;
  indice.disabled = !enLigne || !enJeu || indiceDonne;
}

let enonceAffiche = -1;
function afficherEnonce(numero) {
  if (numero === enonceAffiche) return;
  enonceAffiche = numero;
  const enigme = ENIGMES[numero - 1];
  $("enonce-num").textContent = enigme ? numero : "-";
  $("enonce-titre").textContent = enigme ? enigme.titre : "";
  $("enonce-vide").classList.toggle("cache", !!enigme);
  $("enonce-contenu").classList.toggle("cache", !enigme);
  if (!enigme) return;

  $("enonce-chatgpt").textContent = "ChatGPT : " + enigme.chatgpt;
  $("enonce-question").textContent = enigme.question;
  $("enonce-indice").textContent = enigme.indice;
  $("enonce-reponse").textContent = enigme.reponse;

  const fichiers = $("enonce-fichiers");
  fichiers.replaceChildren();
  for (const f of enigme.fichiers) {
    const div = document.createElement("div");
    div.className = "fichier";
    const nom = document.createElement("span");
    nom.className = "fichier-nom";
    nom.textContent = f.nom;
    const pre = document.createElement("pre");
    pre.textContent = f.code;          // texte brut : le code s'affiche tel quel
    div.append(nom, pre);
    fichiers.appendChild(div);
  }
}

function afficherHistorique(liste) {
  const ol = $("historique");
  const enBas = ol.scrollTop + ol.clientHeight >= ol.scrollHeight - 4;
  ol.replaceChildren();
  for (const evt of liste) {
    const li = document.createElement("li");
    li.className = evt.type;
    const heure = document.createElement("span");
    heure.className = "heure";
    heure.textContent = heureEsp(evt.t);
    const icone = document.createElement("span");
    icone.className = "icone";
    icone.textContent = ICONES[evt.type] || "•";
    const texte = document.createElement("span");
    if (evt.enigme > 0) {
      const b = document.createElement("strong");
      b.textContent = "Énigme " + evt.enigme + " ";
      texte.appendChild(b);
    }
    // textContent (jamais innerHTML) : aucun code ne peut être injecté.
    texte.appendChild(document.createTextNode(evt.texte));
    li.append(heure, icone, texte);
    ol.appendChild(li);
  }
  if (enBas) ol.scrollTop = ol.scrollHeight;
}

// ---------- Messages temporaires ----------
let minuterieMessage = null;
function message(texte) {
  const m = $("message");
  m.textContent = texte;
  m.classList.remove("cache");
  clearTimeout(minuterieMessage);
  minuterieMessage = setTimeout(() => m.classList.add("cache"), 2500);
}

// ---------- Connexion WebSocket ----------
function etatConnexion(enLigne) {
  $("connexion").className = "pastille " + (enLigne ? "en-ligne" : "hors-ligne");
  $("connexion-texte").textContent = enLigne ? "ESP32 connecté" : "ESP32 déconnecté";
  document.querySelectorAll("[data-commande]").forEach((b) => { b.disabled = !enLigne; });
  if (enLigne && etat) majBoutons(etat);
}

async function sessionExpiree() {
  // Si l'ESP32 redirige vers /login, la session n'est plus valide.
  try {
    const r = await fetch("/app.js", { redirect: "manual", cache: "no-store" });
    return r.type === "opaqueredirect";
  } catch {
    return false; // ESP32 injoignable : on réessaiera
  }
}

function connecter() {
  ws = new WebSocket("ws://" + location.host + "/ws");

  ws.onopen = () => {
    delaiReconnexion = 1000;
    etatConnexion(true);
  };

  ws.onmessage = (evenement) => {
    let msg;
    try { msg = JSON.parse(evenement.data); } catch { return; }
    if (msg.type === "etat") {
      afficherEtat(msg);
    } else if (msg.type === "reponse") {
      message(msg.ok ? "Commande envoyée au damier" : "Commande refusée");
    }
  };

  ws.onclose = async () => {
    etatConnexion(false);
    if (await sessionExpiree()) {
      location.href = "/login";
      return;
    }
    setTimeout(connecter, delaiReconnexion);
    delaiReconnexion = Math.min(delaiReconnexion * 2, 10000);
  };
}

// ---------- Boutons ----------
function brancherBoutons() {
  document.querySelectorAll("[data-commande]").forEach((bouton) => {
    bouton.addEventListener("click", () => {
      const question = bouton.dataset.confirmer;
      if (question && !confirm(question)) return;
      if (ws && ws.readyState === WebSocket.OPEN) {
        ws.send(bouton.dataset.commande);
      }
    });
  });
}

construirePlateau();
brancherBoutons();
etatConnexion(false);
connecter();
