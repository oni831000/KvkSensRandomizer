// RawInputMeter.h — mesure le DPI réel de N'IMPORTE QUELLE souris.
//
// Principe : Raw Input (WM_INPUT) donne les déplacements bruts envoyés par la
// souris ("counts"), avant toute accélération ou vitesse du pointeur Windows.
// On déplace la souris d'une distance connue : DPI = counts / distance en pouces.
//
// Doc : https://learn.microsoft.com/windows/win32/inputdev/raw-input
#pragma once

// Lance la mesure interactive dans la console. Retourne le DPI mesuré (0 si annulé).
double measureDpiInteractive(double distanceCm);
