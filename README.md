# mousedpi

Outil Windows en C++17, avec une **interface graphique** (`mousedpi_gui.exe`) et une **ligne de commande** (`mousedpi.exe`), pour **lire et modifier le DPI d'une souris** en dialoguant directement avec son firmware.

- **Logitech (HID++ 2.0)** : lecture et réglage du DPI, liste des DPI supportés, mode profils embarqués / hôte. Gère les features `0x2201` (Adjustable DPI) et `0x2202` (Extended DPI, X/Y séparés, ex. G Pro X Superlight 2).
- **Pulsar CrazyLight / Nordic (protocole « report 8 »)** : X2N, X2, X2H, Xlite et X3 CrazyLight, ainsi que les souris sur récepteur 4K (VID `0x3710` ou `0x3554`). Lecture et réglage du DPI du palier actif, lecture de la batterie, nom du modèle détecté automatiquement.
- **Pulsar (protocole XS-1)** : X2A v3, X3, X2H mini et les dongles 8K (VID `0x3710`). Lecture et réglage du DPI (50 à 26 000, pas de 50) et lecture de la batterie.
- **Toutes les souris** : mesure du DPI *réel* via Raw Input (`mousedpi measure`).
- Architecture prête pour ajouter d'autres marques (voir plus bas).

> Il n'existe pas de protocole universel : chaque fabricant a le sien. Le réglage du DPI marche donc marque par marque, alors que la mesure marche avec toutes les souris.

---

## 1. Installer les outils (une seule fois)

### Option A : MSVC (recommandée)

1. Télécharge **Build Tools for Visual Studio 2022** (ce n'est pas l'IDE Visual Studio) :
   https://visualstudio.microsoft.com/fr/downloads/ → *Outils pour Visual Studio* → *Build Tools pour Visual Studio 2022*.
2. Dans l'installateur, coche la charge de travail **« Développement Desktop en C++ »**. Vérifie que ces éléments sont cochés :
   - MSVC v143 (x64/x86)
   - Windows 11 SDK (ou 10)
   - **Outils CMake C++ pour Windows**
3. Redémarre la session Windows (pour le PATH).

### Option B : MinGW-w64 via MSYS2

1. Installe MSYS2 : https://www.msys2.org
2. Dans le terminal **MSYS2 UCRT64** :
   ```
   pacman -S mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-cmake mingw-w64-ucrt-x86_64-ninja mingw-w64-ucrt-x86_64-gdb
   ```
3. Ajoute `C:\msys64\ucrt64\bin` au **PATH** Windows, puis redémarre VS Code.

---

## 2. Configurer VS Code

1. **Extensions** : à l'ouverture du dossier, VS Code propose les extensions recommandées (`.vscode/extensions.json`). Accepte, ou installe à la main :
   - **C/C++** (`ms-vscode.cpptools`) : IntelliSense et débogueur
   - **CMake Tools** (`ms-vscode.cmake-tools`) : configuration, compilation, lancement
2. **Ouvre le dossier** : *Fichier → Ouvrir le dossier…* → `mousedpi`, puis fais confiance à l'auteur.
3. **Choisis le preset** : `Ctrl+Shift+P` → **CMake: Select Configure Preset**
   - `MSVC (Build Tools Visual Studio 2022)` pour l'option A
   - `MinGW-w64 (MSYS2 UCRT64)` pour l'option B

   CMake Tools lance la configuration automatiquement. La sortie s'affiche dans l'onglet *Output → CMake/Build*.
4. **Choisis le build preset** : `Ctrl+Shift+P` → **CMake: Select Build Preset** → `msvc-debug` (ou `mingw-debug`).
5. **Compile** avec **F7**, ou le bouton *Build* de la barre d'état. Deux exe sont créés :
   - MSVC : `build/msvc/Debug/mousedpi_gui.exe` (interface) et `mousedpi.exe` (ligne de commande)
   - MinGW : `build/mingw/mousedpi_gui.exe` et `build/mingw/mousedpi.exe`
   
   Pour choisir celui que lancent F5 et `Ctrl+F5`, clique sur la cible de lancement dans la barre d'état de CMake Tools (icône ▷), ou fais `Ctrl+Shift+P` → *CMake: Set Launch/Debug Target*.
6. **Lance ou débogue** :
   - **F5** lance la configuration choisie dans le panneau *Exécuter et déboguer*. Prends `Debug MSVC` ou `Debug MinGW (gdb)`.
   - Les arguments se règlent dans `.vscode/launch.json`, champ `"args"`. Par défaut : `get --verbose`.
   - Variante : `Ctrl+Shift+P` → *CMake: Run Without Debugging*. Ses arguments se règlent dans `.vscode/settings.json`, champ `cmake.debugConfig.args`.
7. **IntelliSense** : si les `#include <windows.h>` sont soulignés en rouge, fais `Ctrl+Shift+P` → *C/C++: Select IntelliSense Configuration* → choisis *CMake Tools*.

### Compiler sans VS Code

```
cmake --preset msvc
cmake --build --preset msvc-release
```

---

## 3. Utilisation

Ferme **G HUB** et le **logiciel Pulsar** avant d'utiliser l'outil : ils renverraient leurs propres réglages par-dessus les tiens.

### Interface graphique (`mousedpi_gui.exe`)

L'interface sert surtout à **faire varier la sensibilité KovaaK's (cm/360) au hasard toutes les N minutes, en ne changeant que le DPI de la souris**.

1. **Mouse** : la détection se fait au démarrage. Le bouton *Search* la relance.
2. **KovaaK's sensitivity → Base** : saisis les mêmes valeurs que dans KovaaK's, par exemple 40 cm/360 à 1600 DPI. Ensuite, ne touche plus ni à la sensi ni au DPI dans le jeu.
3. Choisis la variation :
   - **Range** : une plage en cm/360, par exemple de 40 à 47 ;
   - **Percent** : un pourcentage autour de la base, par exemple ±10 %, ce qui donne 36 à 44 cm/360.
4. **Every … minutes** : l'intervalle entre deux changements, 10 par défaut.
5. **Start** : un premier changement est appliqué tout de suite, puis un nouveau à chaque intervalle. La ligne d'état affiche le cm/360 actuel, le DPI et le temps restant avant le prochain changement.
6. **Stop** : arrête la session et remet la souris au DPI de base. Fermer la fenêtre pendant une session fait la même chose.
7. **Change now** : force un changement immédiat. Pendant une session, le compte à rebours repart à zéro.

Chaque changement est noté dans le journal avec l'heure, la cible, le DPI appliqué et le cm/360 réel après arrondi au pas de la souris.

Le calcul : DPI = DPI de base × cm/360 de base ÷ cm/360 voulu. Par exemple, 40 cm à 1600 DPI devient 45 cm à 1422 DPI, arrondi à 1420 sur une Pulsar (45,07 cm).

Autres fonctions :
- **DPI** : *Read* affiche le DPI, la batterie, le mode et les DPI supportés. *Apply* règle une valeur précise.
- **Profiles (Logitech)** : passe la souris en mode embarqué ou en mode hôte.
- **Show packets** : affiche les trames échangées, comme `-v`.
- **Dump HID** : liste les collections HID, comme `mousedpi dump`.

> La mesure du DPI réel n'existe plus que dans la ligne de commande (`mousedpi measure`).

### Ligne de commande (`mousedpi.exe`)

```
mousedpi list                     souris détectées
mousedpi get                      DPI actuel + DPI supportés + mode
mousedpi set 1600                 règle 1600 DPI
mousedpi set 800 --y 900          X et Y séparés (si la souris le gère)
mousedpi mode                     affiche le mode (embarqué / hôte)
mousedpi mode host                le PC prend la main (jusqu'au débranchement)
mousedpi mode onboard             retour aux profils embarqués
mousedpi measure 10               mesure le DPI réel sur 10 cm
mousedpi dump                     liste toutes les collections HID
```

Options :
- `-d <n>` choisit la souris (numéro affiché par `list`)
- `-v` ou `--verbose` affiche **chaque trame HID++** envoyée et reçue. C'est le meilleur moyen de comprendre le protocole.

**Mode embarqué / hôte (Logitech).** Sans G HUB, la souris utilise les profils stockés dans sa mémoire.
- **En USB (câble)**, `set` écrit le DPI en direct sans changer de mode. Le bouton DPI ou un changement de profil remettent ensuite les valeurs du profil.
- **Via le récepteur sans fil**, la souris refuse les écritures en direct en mode embarqué. `set` la passe donc d'abord en mode **hôte**. Ce changement est **persistant** : la souris ignore ses profils jusqu'à `mousedpi mode onboard`, ou jusqu'à ce que G HUB reprenne la main. Les profils stockés ne sont pas modifiés.

Cette logique est la même que celle d'OpenMouse.

---

## 4. Architecture

```
src/
  main.cpp                         ligne de commande
  gui/GuiMain.cpp                  interface graphique Win32 (thread worker + journal)
  gui/app.manifest, app.rc         style visuel moderne + mise à l'échelle
  hid/HidDevice.*                  API HID Windows : énumération, lecture/écriture avec timeout
  core/IMouseBackend.h             interface commune à toutes les marques
  core/BackendRegistry.cpp         liste des détecteurs de marques, arrondi des DPI
  core/Verbose.h                   journal (console ou fenêtre) et option verbose
  backends/logitech/Hidpp20.*      transport HID++ 2.0 (trames, IRoot, erreurs)
  backends/logitech/LogitechBackend.*  features DPI 0x2201 / 0x2202 et profils 0x8100
  backends/pulsar/PulsarFlashBackend.* Pulsar CrazyLight / Nordic (mémoire de config, rapport 0x08)
  backends/pulsar/PulsarModelNames.h   noms des modèles Pulsar (CID/MID)
  backends/pulsar/PulsarXs1Backend.*   Pulsar XS-1 (feature reports de 64 octets)
  measure/RawInputMeter.*          mesure du DPI réel (WM_INPUT)
```

### Le protocole HID++ en bref

Une trame longue fait 20 octets :

```
11  01  07  5B  00 06 40 ...
│   │   │   │   └ paramètres (16 octets)
│   │   │   └ (fonction << 4) | software ID   ici fonction 5, swid 0xB
│   │   └ index de la feature SUR CETTE SOURIS
│   └ index du périphérique (0xFF direct, 1..6 via récepteur)
└ report ID (0x11 = long)
```

1. `IRoot.getFeature(0x2202)` : la feature IRoot est toujours à l'index 0. Elle renvoie l'index de la feature 0x2202 sur ta souris.
2. On appelle les fonctions de cette feature à cet index.

| Feature | Fonction | Rôle |
|---|---|---|
| 0x2201 | 1 | liste des DPI |
| 0x2201 | 2 / 3 | lire / écrire le DPI |
| 0x2202 | 1 | capacités (Y séparé, LOD) |
| 0x2202 | 2 | plages de DPI (paginées) |
| 0x2202 | 5 / 6 | lire / écrire X, Y, LOD |
| 0x8100 | 1 / 2 | écrire / lire le mode (1 = embarqué, 2 = hôte) |

Références : OpenMouse (`OpenMouse-Project/mouse-protocol`, fichier `src/drivers/logitech/hidpp.ts`, AGPL), Solaar (`logitech_receiver/`), noyau Linux (`drivers/hid/hid-logitech-hidpp.c`), libratbag (`src/hidpp20.c`).

### Le protocole Pulsar « report 8 » en bref (CrazyLight)

Repris d'OpenMouse (`src/pulsar/index.ts` et `src/drivers/pulsar/pulsar-hid.ts`). Ce protocole ne passe pas par des fonctions : on lit et on écrit directement dans la mémoire de configuration de la souris.

- **Paquet** : rapport `0x08` de 16 octets, `[cmd] [statut] [adresse hi] [adresse lo] [longueur] [données ×10] [checksum]`. Le checksum vaut `0x55 - (0x08 + somme des octets 0 à 14)`.
- **Commandes** : `01` identification (CID/MID), `03` prise de contrôle (1 = on, 0 = off), `04` batterie, `07` écriture mémoire, `08` lecture mémoire.
- **Adresses** : `0x04` = numéro du palier DPI actif, `0x0C + palier × 4` = valeur du palier sur 4 octets `[v, v, drapeaux, checksum]`.
- **Pour régler le DPI** : prise de contrôle → lecture du palier actif → écriture des 4 octets → relecture → fin de contrôle.

`set` modifie la valeur **du palier actif**, et cette valeur reste en mémoire. Le bouton DPI passe toujours d'un palier à l'autre.

### Le protocole Pulsar XS-1 en bref

Repris d'OpenMouse (`src/pulsar/index.ts` et `src/drivers/pulsar/pulsar-xs1-hid.ts`).

- **Interface** : la collection avec Usage Page `0xFFFF` / Usage `0x01`, qui échange des **feature reports** de 64 octets sans Report ID.
- **Format** : `[00] [commande...] [zéros] [checksum lo] [checksum hi]`. Le checksum est la somme des octets 0 à 61, sur 16 bits.
- **Lecture** : `HidD_SetFeature` envoie la commande, on attend 25 ms, puis `HidD_GetFeature` lit la réponse.
- **Commandes utilisées** :

| Commande | Rôle |
|---|---|
| `05 82 05` | lire le DPI : X aux octets 7-8, Y aux octets 9-10, en little-endian |
| `05 02 05 00 00 01 Xlo Xhi Ylo Yhi` | écrire le DPI |
| `08 81 01` | lire la batterie (octet 6) |

**À vérifier au premier essai.** Lance `mousedpi dump` et regarde la colonne `feat` de la collection `UsagePage FFFF Usage 0001` :
- si elle vaut 64, le `00` du paquet sert de Report ID ;
- si elle vaut 65, l'outil ajoute un `00` devant.

Les deux cas sont gérés. Si ça ne répond pas, lance `mousedpi get -v` et compare les trames avec celles d'OpenMouse.

---

## 5. Ajouter une autre marque

1. **Trouve l'interface** : `mousedpi dump` liste les collections. Cherche celles de ta souris avec un Usage Page ≥ `0xFF00`.
2. **Trouve le protocole** :
   - D'abord dans **OpenMouse** : https://github.com/OpenMouse-Project/mouse-protocol. Le codec de chaque marque est dans `src/<marque>/`, le pilote WebHID dans `src/drivers/<marque>/`, les notes dans `docs/` et les captures USB dans `captures/`. Le projet est sous licence AGPL : si tu recopies leur code, ton projet doit passer en AGPL.
   - Sinon dans OpenRGB, libratbag ou rivalcfg (SteelSeries).
   - Sinon, avec USBPcap + Wireshark : capture le trafic pendant que le logiciel officiel change le DPI, et compare les trames entre deux valeurs.
3. **Crée** `src/backends/<marque>/` avec une classe qui hérite de `IMouseBackend`, plus une fonction `detect<Marque>(out)`.
   - Beaucoup de marques utilisent des *feature reports* plutôt que des rapports de sortie. Pour ça, ajoute à `HidDevice` des méthodes autour de `HidD_SetFeature` / `HidD_GetFeature`.
4. **Ajoute** l'appel dans `src/core/BackendRegistry.cpp` et le `.cpp` dans `CMakeLists.txt`.

---

## Dépannage

- **« Aucune souris compatible »** : bouge la souris pour la réveiller, ferme G HUB, puis relance avec `-v`.
- **Timeouts sur un récepteur** : c'est normal pour les index où aucune souris n'est appairée. La détection prend 1 à 2 secondes.
- **Erreur `InvalidArgument` / `OutOfRange`** : valeur refusée par la souris. Compare avec la liste de `get`.
