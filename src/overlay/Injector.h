// Injector.h — recherche d'un processus et chargement d'une DLL dans celui-ci.
//
// Méthode classique LoadLibraryW + CreateRemoteThread :
//   1. VirtualAllocEx  : on réserve de la mémoire dans le processus cible ;
//   2. WriteProcessMemory : on y écrit le chemin de la DLL ;
//   3. CreateRemoteThread : on lance LoadLibraryW(chemin) dans le processus cible.
// kernel32.dll est chargée à la même adresse dans tous les processus d'une session,
// donc l'adresse de LoadLibraryW est la même chez nous et chez KovaaK's.
#pragma once

#include <string>

// PID du premier processus dont le nom d'exe est exactement `exeName` (casse ignorée), 0 sinon.
unsigned long findProcessId(const wchar_t* exeName);

// true si le module `dllName` est déjà chargé dans le processus.
bool isModuleLoaded(unsigned long pid, const wchar_t* dllName);

// Charge la DLL dans le processus. En cas d'échec, `error` décrit la cause.
bool injectDll(unsigned long pid, const std::wstring& dllPath, std::string& error);
