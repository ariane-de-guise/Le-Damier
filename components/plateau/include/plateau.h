/*
 * Composant "plateau" : lecture des reed switches du damier 4 x 4.
 *
 * Les 16 cases sont nommées comme sur la boîte (vue du dessus, côté joueur
 * en bas) :
 *
 *        A    B    C    D
 *   4  [A4] [B4] [C4] [D4]
 *   3  [A3] [B3] [C3] [D3]
 *   2  [A2] [B2] [C2] [D2]
 *   1  [A1] [B1] [C1] [D1]     <- côté joueur
 *
 * Un plateau est représenté par un masque de bits (plateau_t) :
 * bit i = 1 si un pion est posé sur la case i.
 * Une case hors service (reed brisé) n'est jamais détectée.
 */
#pragma once

#include <stdint.h>
#include <stddef.h>

#define PLATEAU_NB_CASES 16

typedef uint16_t plateau_t;

/* Indice = rangée * 4 + colonne (A=0 ... D=3, rangée 1 = 0). */
typedef enum {
    CASE_A1 = 0, CASE_B1, CASE_C1, CASE_D1,
    CASE_A2,     CASE_B2, CASE_C2, CASE_D2,
    CASE_A3,     CASE_B3, CASE_C3, CASE_D3,
    CASE_A4,     CASE_B4, CASE_C4, CASE_D4,
} case_id_t;

/* Masque d'une seule case, ex. : BIT_CASE(CASE_B4) | BIT_CASE(CASE_D4) */
#define BIT_CASE(c) ((plateau_t)(1u << (c)))

/* Configure les broches des reeds (à appeler une fois au démarrage). */
void plateau_init(void);

/* Lecture brute, sans anti-rebond. */
plateau_t plateau_lire(void);

/* Lecture stable : attend 3 lectures identiques espacées de 10 ms. */
plateau_t plateau_lire_stable(void);

/* Cases qui ne peuvent pas être détectées (reed brisé ou non branché). */
plateau_t plateau_cases_hors_service(void);

/* Nom d'une case ("A1", "B1", ...). */
const char *plateau_nom_case(int indice);

/* Écrit la liste des cases occupées dans buf, ex. "A1 C1 B4 D4". */
void plateau_formater(plateau_t p, char *buf, size_t taille);
