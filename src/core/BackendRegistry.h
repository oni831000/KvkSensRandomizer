// BackendRegistry.h — détecte toutes les souris pour lesquelles on a un backend.
#pragma once

#include "IMouseBackend.h"

#include <memory>
#include <vector>

std::vector<std::unique_ptr<IMouseBackend>> detectAllMice();
