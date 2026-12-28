# Table du matériel du 63F09 (version 1)

Copyright (C) 2026 Dr. BERTRAND Joel, Claude

But : ajouter, retirer ou déplacer un périphérique sans recompiler le système. Un type nouveau ne demande que son pilote.

## 1. Qui fait quoi

| Matériel | Comment il est connu |
|---|---|
| blocs du SoC | table dans la ROM du moniteur (donc dans le bitstream) |
| slots du compagnon | sondés par la console (registre 0 de chaque slot) |
| PCIe, USB | énumérés par le système ; absents de la table |

La console réunit les deux premiers en une table et la donne au système avec la HWRPB. Le système ne sonde pas le SoC.

## 2. Format

Tout est grand boutiste. Une table = un en-tête suivi de `count` entrées contiguës. Aucune chaîne de caractères.

En-tête (24 octets) :

| Décalage | Taille | Champ |
|---|---|---|
| 0 | 4 | signature `$48575431` ("HWT1") |
| 4 | 2 | version du format : 1 |
| 6 | 2 | taille d'une entrée : 32 (un lecteur accepte plus grand et saute la suite) |
| 8 | 4 | nombre d'entrées, 128 au plus |
| 12 | 4 | taille totale = 24 + nombre × taille d'entrée |
| 16 | 4 | CRC-32 (IEEE) de la table, ce champ à 0 |
| 20 | 4 | réservé, 0 |

Entrée (32 octets) :

| Décalage | Taille | Champ |
|---|---|---|
| 0 | 4 | identifiant : `$63Fnn` en bits 31-12, version du bloc en bits 11-0 (convention du compagnon) |
| 4 | 1 | bus : 0 SoC, 1 slot du compagnon |
| 5 | 1 | numéro d'instance (ACIA0 : 0, ACIA1 : 1) ; pour un slot, son numéro |
| 6 | 2 | drapeaux : bit 0 utilisé par la console, les autres à 0 |
| 8 | 8 | adresse physique (36 bits utiles) |
| 16 | 4 | taille en octets |
| 20 | 1 | genre d'interruption : 0 aucune, 1 EIRQ du SoC, 2 source du compagnon |
| 21 | 1 | numéro (EIRQ 0 à 23, ou pour le compagnon le numéro du slot) |
| 22 | 2 | réservé, 0 |
| 24 | 4 | horloge du bloc en Hz, 0 si sans objet |
| 28 | 4 | seconde fenêtre de registres, 32 bits bas de son adresse (0 : aucune) : les FIFO des ACIA |

Les broches d'interruption externes (FIRQ, IRQ, EIRQ 0 à 7) ne sont pas des blocs : elles ne sont pas dans la table.
La broche IRQ porte aussi l'interruption unique du compagnon (ALERT_n).

## 3. Contenu pour le SoC actuel

Relevé dans `SoC.vhd`, `74F154.vhd` et la carte mémoire extraite du VHDL. Adresses `$F_xxxx_xxxx`.

| Bloc | Identifiant | Adresse | Taille | EIRQ |
|---|---|---|---|---|
| PIA0 à PIA4 | 63F21 | `FFFEF000`, `F002`, `F004`, `F006`, `F008` | 2 | 19, 18, 17, 16, 8 |
| ACIA0, ACIA1 | 63F50 | `FFFEE000`, `E004` | 4 | 23, 22 |
| PTM0, PTM1 | 63F40 | `FFFED000`, `D008` | 8 | 21, 20 |
| SPI0 | 63F52 | `FFFEC000` | 4 | 13 |
| TWI0 | 63F54 | `FFFEB000` | 8 | 12 |
| BAC (et sommeil) | 63F81 | `FFFEA000` | 64 | 14 |
| WDG0 | 63F46 | `FFFE9000` | 5 | aucune |
| DMA | 63F44 | `FFFE4000` à `FFFE8FFF` | 20 Kio | 15 |
| I2S0 | 63F35 | `FFFE3000` | 8 | 11 |
| PS20 | 63F20 | `FFFE2000` | 8 | 10 |
| AMC (lien) | 63F42 | `FFFE1000` | 4 Kio | aucune |
| ETH0 | 63F62 | `FFFE0000` | 64 | 9 |

La ROM, la RAM interne et les MMU ne sont pas des périphériques : pas d'entrée. Les adresses, les tailles et les lignes
EIRQ sont comparées à `74F154.vhd` et `SoC.vhd` par `tools/mkhwtable.py --check` (aucune différence le 2026-12-28).
Horloges : SYSCLK 24 MHz (ACIA, PTM, WDG, I2S, PS/2), PERCLK 400 MHz (SPI, TWI), 50 MHz (Ethernet), 0 ailleurs.

## 4. Compagnon

| Slot | Identifiant | Bloc | Interruption |
|---|---|---|---|
| 0, 4, 5, 6 | 63F98 | SATA (ports 0 à 3) | oui |
| 1 | 63F45 | écran | oui |
| 2 | 63F70 | PCIe | oui |
| 3 | 63F63 | Ethernet | oui |
| 7 | 63F73 | ICAP | aucune |
| 8 | 63F60 | USB | oui |
| 9 | `$50513637` | calcul P/Q | oui |
| 10 | 63F68 | IOMMU | oui |
| 15 | 63F71 | carte du compagnon | aucune |

**Décidé (2026-12-28) :** le mot des sources (registre 6 du slot 15, 16 bits) a un bit par slot : le bit n est le bloc du
slot n. Il n'y a donc aucune correspondance à connaître. L'adresse d'un slot est `$E_0000_0000 + $8000 x slot`, et non son
alias `$F_E...`, que le système coupe.

Décidé : l'identifiant du calcul P/Q, hors de la convention `$63Fnn`, sera harmonisé à cette occasion.

## 5. Place dans la ROM et transmission

- Un mot à `$FFFFFFB8` donne l'adresse de la table. La zone au-dessus est prise : `$FFFFFFBC` est l'adresse de la pile de
  secours, puis viennent les vecteurs à `$FFFFFFC0`.
- `tools/mkhwtable.py` est la seule source de la liste : il écrit la table que le moniteur met en ROM.
- La console vérifie la table de la ROM (`srm/src/hwtable.c`), ajoute une entrée par slot qui répond, marque l'ACIA de la
  console, recalcule le CRC et la place dans le bloc d'information, après les chaînes. Avec un moniteur plus ancien, la
  table est refusée et il n'y en a pas.
- HWRPB version 4 (la 3 a ajouté `reboot`) : deux champs à la fin, `hwtable` (adresse) et `hwtable_size`.
- Essais : `tests/run_hwtable.py` (données abîmées et aléatoires sous ASan), `tests/run_boot.py` (ce que le noyau reçoit).

## 6. Règles du système (sécurité)

- Le noyau recopie la table avant de l'utiliser, puis vérifie : signature, version, taille d'entrée, nombre, taille totale
  sans débordement, CRC ; chaque adresse dans l'espace des registres (SoC ou compagnon), alignée, jamais en mémoire vive.
- Une table refusée : démarrage minimal sur la console série, avec un message.
- Une entrée d'identifiant inconnu est ignorée.
- Jamais donnés à un serveur : MMU, BAC, ROM, RAM interne. DMA et IOMMU : au seul serveur d'E/S.
- Un serveur par type de périphérique : le SoC regroupe les blocs d'un même type dans une page de 4 Ko (PIA ; ACIA0 et
  ACIA1 ; PTM0 et PTM1), qui est donnée entière à ce serveur.
- Aucun programme utilisateur n'a de périphérique dans son espace : il passe par un message au serveur, qui vérifie la
  demande avant de toucher aux registres.
- La console ACIA0 passe au serveur ACIA ; le noyau n'y écrit plus que pour un arrêt fatal.
- La page des PTM va au serveur PTM, qui ne pilote que PTM1 ; PTM0 (préemption) reste réservé au noyau, et aucune
  demande ne doit pouvoir y conduire à une écriture.
- Le CRC détecte une erreur, pas une falsification : la confiance vient de ce que la ROM n'est pas modifiable par le système.
