// HidDevice.h — petite couche au-dessus de l'API HID de Windows.
//
// Sous Windows, chaque "collection" HID d'un périphérique apparaît comme un
// périphérique séparé, avec son propre chemin (\\?\hid#vid_046d&pid_c547&mi_02&col02#...).
// Une souris gaming expose typiquement :
//   - la collection souris (Usage Page 0x01 / Usage 0x02)  -> verrouillée par Windows
//   - une ou plusieurs collections "vendor" (Usage Page >= 0xFF00) -> c'est là qu'on parle au firmware
//
// Doc : https://learn.microsoft.com/windows-hardware/drivers/hid/introduction-to-hid-concepts
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

struct HidDeviceInfo {
    std::wstring path;       // chemin à passer à CreateFile
    uint16_t vendorId = 0;   // VID (0x046D = Logitech)
    uint16_t productId = 0;  // PID
    uint16_t usagePage = 0;  // 0x0001 = Generic Desktop, 0xFF00+ = vendor
    uint16_t usage = 0;
    uint16_t inputReportLength = 0;   // taille d'un rapport d'entrée, ID inclus
    uint16_t outputReportLength = 0;  // taille d'un rapport de sortie, ID inclus
    uint16_t featureReportLength = 0;
    std::wstring product;    // nom du produit (peut être vide)
};

// Liste toutes les collections HID présentes sur la machine.
std::vector<HidDeviceInfo> enumerateHidDevices();

class HidDevice {
public:
    explicit HidDevice(const HidDeviceInfo& info);
    ~HidDevice();

    HidDevice(const HidDevice&) = delete;
    HidDevice& operator=(const HidDevice&) = delete;

    // Ouvre le périphérique en lecture/écriture. Retourne false en cas d'échec.
    bool open();
    bool isOpen() const;

    // Envoie un rapport de sortie. data[0] doit être le Report ID.
    // Le buffer est complété par des zéros jusqu'à outputReportLength.
    bool write(const std::vector<uint8_t>& data);

    // Lit un rapport d'entrée. Retourne le nombre d'octets lus, 0 si timeout, -1 si erreur.
    int read(std::vector<uint8_t>& out, int timeoutMs);

    // Vide les rapports en attente (réponses tardives, notifications...).
    void flush();

    // "Feature reports" : échanges à la demande, utilisés par beaucoup de marques
    // (Pulsar, Razer...). data[0] = Report ID (0 si le périphérique n'en utilise pas).
    // Le buffer est ajusté à featureReportLength.
    bool setFeature(const std::vector<uint8_t>& data);
    // Lit un feature report. out[0] doit contenir le Report ID voulu.
    bool getFeature(std::vector<uint8_t>& out);

    const HidDeviceInfo& info() const { return info_; }

private:
    HidDeviceInfo info_;
    void* handle_ = nullptr;     // HANDLE (on évite d'inclure windows.h dans le header)
    void* readEvent_ = nullptr;  // HANDLE d'événement pour les lectures asynchrones
    void* writeEvent_ = nullptr;
};

// Petit utilitaire d'affichage : "11 01 00 1B ..."
std::string toHex(const uint8_t* data, size_t len);
std::string narrow(const std::wstring& w);
