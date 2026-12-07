// Verbose.h — option --verbose et journal partagés par tous les backends.
//
// Les backends n'écrivent jamais directement dans la console : ils passent par
// logMsg(). La ligne de commande affiche dans la console, l'interface graphique
// redirige vers sa zone de journal via g_logSink.
#pragma once

#include <cstdarg>
#include <cstdio>
#include <functional>
#include <string>

// true = afficher les trames envoyées / reçues
inline bool g_verbose = false;

// Si défini, reçoit tout le texte journalisé (sinon : console).
inline std::function<void(const std::string&)> g_logSink;

inline void logMsg(const char* fmt, ...) {
    char buf[1024];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    if (g_logSink) g_logSink(buf);
    else std::fputs(buf, stdout);
}
