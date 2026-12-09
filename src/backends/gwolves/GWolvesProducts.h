// GWolvesProducts.h — généré depuis OpenMouse (src/drivers/gwolves/products.ts, AGPL-3.0).
// Liste des souris G-Wolves (VID 0x33E4) et de leur famille de protocole.
#pragma once

#include <cstdint>

enum class GWolvesProtocol { Xvi0, Xvi1, Xvi1New };

struct GWolvesProduct {
    uint16_t pid;
    const char* model;
    bool wireless;
    bool verified;  // testé sur matériel par OpenMouse
    GWolvesProtocol protocol;
};

inline constexpr GWolvesProduct GWOLVES_PRODUCTS[] = {
    {0x5618, "HTX Ultra", false, true, GWolvesProtocol::Xvi0},
    {0x3854, "8K receiver", true, true, GWolvesProtocol::Xvi0},
    {0x5219, "HTS Plus Pro", false, false, GWolvesProtocol::Xvi0},
    {0x5418, "HTS Plus", false, false, GWolvesProtocol::Xvi0},
    {0x4718, "Lycan", false, false, GWolvesProtocol::Xvi0},
    {0x4719, "Lycan", false, false, GWolvesProtocol::Xvi0},
    {0x5619, "HTX Ultra", false, false, GWolvesProtocol::Xvi0},
    {0x5419, "HTS Plus", false, false, GWolvesProtocol::Xvi0},
    {0x3619, "Fenrir Pro", false, false, GWolvesProtocol::Xvi0},
    {0x2719, "HTX Mini", false, false, GWolvesProtocol::Xvi0},
    {0x4219, "WARG", false, false, GWolvesProtocol::Xvi0},
    {0x2619, "HTX Mini Asym", false, false, GWolvesProtocol::Xvi0},
    {0x3519, "Fenrir Asym", false, false, GWolvesProtocol::Xvi0},
    {0x3808, "HTM Plus", false, false, GWolvesProtocol::Xvi1New},
    {0x3817, "HTM Plus", true, false, GWolvesProtocol::Xvi1New},
    {0x6808, "HSK Pro 2.0", false, false, GWolvesProtocol::Xvi1New},
    {0x6817, "HSK Pro 2.0", true, false, GWolvesProtocol::Xvi1New},
    {0x5608, "HTXU", false, false, GWolvesProtocol::Xvi1New},
    {0x5617, "HTXU", true, false, GWolvesProtocol::Xvi1New},
    {0x3608, "Fenrir Pro", false, false, GWolvesProtocol::Xvi1New},
    {0x3617, "Fenrir Pro", true, false, GWolvesProtocol::Xvi1New},
    {0x3908, "VUK", false, false, GWolvesProtocol::Xvi1},
    {0x3917, "VUK", true, false, GWolvesProtocol::Xvi1},
    {0x7904, "HT-S2", false, false, GWolvesProtocol::Xvi1},
    {0x7913, "HT-S2", true, false, GWolvesProtocol::Xvi1},
    {0x3708, "Fenir Max", false, false, GWolvesProtocol::Xvi1},
    {0x3717, "Fenir Max", true, false, GWolvesProtocol::Xvi1},
    {0x5308, "HTS Ultra", false, false, GWolvesProtocol::Xvi1},
    {0x5317, "HTS Ultra", true, false, GWolvesProtocol::Xvi1},
    {0x7704, "HTR", false, false, GWolvesProtocol::Xvi1},
    {0x7713, "HTR", true, false, GWolvesProtocol::Xvi1},
    {0x3508, "Fenrir", false, true, GWolvesProtocol::Xvi1},
    {0x3517, "Fenrir", true, true, GWolvesProtocol::Xvi1},
    {0x7908, "HT-S2 Pro", false, false, GWolvesProtocol::Xvi1},
    {0x7917, "HT-S2 Pro", true, false, GWolvesProtocol::Xvi1},
    {0x5808, "HSK Pro", false, false, GWolvesProtocol::Xvi1},
    {0x5817, "HSK Pro", true, false, GWolvesProtocol::Xvi1},
    {0x2708, "HTX Mini", false, false, GWolvesProtocol::Xvi1},
    {0x2717, "HTX Mini", true, true, GWolvesProtocol::Xvi1},
    {0x7204, "HSK Lite", false, false, GWolvesProtocol::Xvi1},
    {0x7203, "HSK Lite", true, false, GWolvesProtocol::Xvi1},
    {0x5807, "HSK Pro", true, true, GWolvesProtocol::Xvi1},
    {0x5407, "HTS Plus", true, false, GWolvesProtocol::Xvi1},
    {0x5707, "HTX", true, false, GWolvesProtocol::Xvi1},
    {0x5907, "HSK Plus", true, false, GWolvesProtocol::Xvi1},
    {0x5408, "HTS Plus", false, false, GWolvesProtocol::Xvi1},
    {0x5417, "HTS Plus", true, false, GWolvesProtocol::Xvi1},
    {0x5708, "HTX", false, false, GWolvesProtocol::Xvi1},
    {0x5717, "HTX", true, false, GWolvesProtocol::Xvi1},
    {0x5908, "HSK Plus", false, false, GWolvesProtocol::Xvi1},
    {0x5917, "HSK Plus", true, false, GWolvesProtocol::Xvi1},
    {0x7708, "HTR Pro", false, false, GWolvesProtocol::Xvi1},
    {0x7717, "HTR Pro", true, false, GWolvesProtocol::Xvi1},
    {0x5804, "HSK Pro ACE", false, false, GWolvesProtocol::Xvi1},
    {0x5803, "HSK Pro ACE", true, false, GWolvesProtocol::Xvi1},
    {0x5404, "HTS Plus ACE", false, false, GWolvesProtocol::Xvi1},
    {0x5403, "HTS Plus ACE", true, false, GWolvesProtocol::Xvi1},
    {0x5704, "HTX ACE", false, false, GWolvesProtocol::Xvi1},
    {0x5703, "HTX ACE", true, false, GWolvesProtocol::Xvi1},
    {0x5904, "HSK Plus ACE", false, false, GWolvesProtocol::Xvi1},
    {0x5903, "HSK Plus ACE", true, false, GWolvesProtocol::Xvi1},
    {0x001a, "HT-S ACE", false, true, GWolvesProtocol::Xvi1},
    {0x00aa, "HT-S ACE", true, true, GWolvesProtocol::Xvi1},
};

// Souris derrière le récepteur partagé XVI:0 (0x3854) : MID renvoyé par la poignée de main.
struct GWolvesReceiverModel { uint8_t mid; const char* model; };
inline constexpr GWolvesReceiverModel GWOLVES_RECEIVER_MODELS[] = {
    {2, "HTS Plus"},
    {4, "Lycan"},
    {5, "HTX Ultra"},
    {6, "Lycan"},
    {7, "HTX Ultra"},
    {8, "HTS Plus"},
    {9, "Fenrir Pro"},
    {10, "HTX Mini"},
    {11, "HTS Plus Pro"},
    {12, "WARG"},
    {13, "HTX Mini Asym"},
    {17, "Fenrir Asym"},
};
