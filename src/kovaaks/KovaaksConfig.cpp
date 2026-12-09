#include "KovaaksConfig.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <cmath>
#include <cstdlib>
#include <map>
#include <memory>
#include <stdexcept>
#include <vector>

namespace
{

    // ---------------------------------------------------------------------------
    // Lecture de fichiers
    // ---------------------------------------------------------------------------
    std::string widenToUtf8(const std::wstring &w)
    {
        if (w.empty())
            return {};
        int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
        std::string s(n, '\0');
        WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), s.data(), n, nullptr, nullptr);
        return s;
    }

    std::wstring utf8ToWide(const std::string &s)
    {
        if (s.empty())
            return {};
        int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
        std::wstring w(n, L'\0');
        MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), w.data(), n);
        return w;
    }

    // Lit tout le fichier en UTF-8 (gère les BOM UTF-8 et UTF-16 LE).
    // FILE_SHARE_WRITE : KovaaK's peut être en train d'écrire le fichier.
    bool readTextFile(const std::wstring &path, std::string &out)
    {
        HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                               nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE)
            return false;
        LARGE_INTEGER size{};
        if (!GetFileSizeEx(h, &size) || size.QuadPart > 32 * 1024 * 1024)
        {
            CloseHandle(h);
            return false;
        }
        std::string data((size_t)size.QuadPart, '\0');
        DWORD got = 0;
        BOOL ok = ReadFile(h, data.data(), (DWORD)data.size(), &got, nullptr);
        CloseHandle(h);
        if (!ok)
            return false;
        data.resize(got);

        if (data.size() >= 2 && (uint8_t)data[0] == 0xFF && (uint8_t)data[1] == 0xFE)
        { // UTF-16 LE
            std::wstring w((data.size() - 2) / 2, L'\0');
            memcpy(w.data(), data.data() + 2, w.size() * 2);
            out = widenToUtf8(w);
        }
        else if (data.size() >= 3 && (uint8_t)data[0] == 0xEF && (uint8_t)data[1] == 0xBB && (uint8_t)data[2] == 0xBF)
        {
            out = data.substr(3);
        }
        else
        {
            out = std::move(data);
        }
        return true;
    }

    bool fileExists(const std::wstring &path)
    {
        DWORD a = GetFileAttributesW(path.c_str());
        return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
    }

    // ---------------------------------------------------------------------------
    // Mini parseur JSON (objets, tableaux, chaînes, nombres, booléens, null)
    // ---------------------------------------------------------------------------
    struct Json
    {
        enum Type
        {
            Null,
            Bool,
            Number,
            String,
            Array,
            Object
        } type = Null;
        bool b = false;
        double num = 0;
        std::string str;
        std::vector<std::shared_ptr<Json>> arr;
        std::vector<std::pair<std::string, std::shared_ptr<Json>>> obj; // ordre conservé

        const Json *get(const std::string &key) const
        {
            for (const auto &kv : obj)
                if (kv.first == key)
                    return kv.second.get();
            return nullptr;
        }
        // Cherche une clé égale à `name` ou finissant par "::name" / ":name".
        const Json *getBySuffix(const std::string &name) const
        {
            for (const auto &kv : obj)
            {
                const std::string &k = kv.first;
                if (k == name)
                    return kv.second.get();
                if (k.size() > name.size() && k.compare(k.size() - name.size(), name.size(), name) == 0 &&
                    k[k.size() - name.size() - 1] == ':')
                    return kv.second.get();
            }
            return nullptr;
        }
    };

    class JsonParser
    {
    public:
        explicit JsonParser(const std::string &s) : s_(s) {}
        std::shared_ptr<Json> parse()
        {
            auto v = value();
            ws();
            if (p_ != s_.size())
                throw std::runtime_error("trailing characters");
            return v;
        }

    private:
        const std::string &s_;
        size_t p_ = 0;

        void ws()
        {
            while (p_ < s_.size() && std::isspace((unsigned char)s_[p_]))
                ++p_;
        }
        char peek()
        {
            ws();
            if (p_ >= s_.size())
                throw std::runtime_error("unexpected end");
            return s_[p_];
        }
        void expect(char c)
        {
            if (peek() != c)
                throw std::runtime_error(std::string("expected ") + c);
            ++p_;
        }

        std::shared_ptr<Json> value()
        {
            auto v = std::make_shared<Json>();
            char c = peek();
            if (c == '{')
            {
                v->type = Json::Object;
                ++p_;
                if (peek() == '}')
                {
                    ++p_;
                    return v;
                }
                for (;;)
                {
                    std::string k = string();
                    expect(':');
                    v->obj.emplace_back(k, value());
                    if (peek() == ',')
                    {
                        ++p_;
                        continue;
                    }
                    expect('}');
                    return v;
                }
            }
            if (c == '[')
            {
                v->type = Json::Array;
                ++p_;
                if (peek() == ']')
                {
                    ++p_;
                    return v;
                }
                for (;;)
                {
                    v->arr.push_back(value());
                    if (peek() == ',')
                    {
                        ++p_;
                        continue;
                    }
                    expect(']');
                    return v;
                }
            }
            if (c == '"')
            {
                v->type = Json::String;
                v->str = string();
                return v;
            }
            if (s_.compare(p_, 4, "true") == 0)
            {
                p_ += 4;
                v->type = Json::Bool;
                v->b = true;
                return v;
            }
            if (s_.compare(p_, 5, "false") == 0)
            {
                p_ += 5;
                v->type = Json::Bool;
                return v;
            }
            if (s_.compare(p_, 4, "null") == 0)
            {
                p_ += 4;
                return v;
            }
            // nombre
            const char *begin = s_.c_str() + p_;
            char *end = nullptr;
            v->num = std::strtod(begin, &end);
            if (end == begin)
                throw std::runtime_error("invalid value");
            p_ += end - begin;
            v->type = Json::Number;
            return v;
        }

        std::string string()
        {
            expect('"');
            std::string out;
            while (p_ < s_.size() && s_[p_] != '"')
            {
                char c = s_[p_++];
                if (c != '\\')
                {
                    out += c;
                    continue;
                }
                if (p_ >= s_.size())
                    break;
                char e = s_[p_++];
                switch (e)
                {
                case 'n':
                    out += '\n';
                    break;
                case 't':
                    out += '\t';
                    break;
                case 'r':
                    out += '\r';
                    break;
                case 'b':
                    out += '\b';
                    break;
                case 'f':
                    out += '\f';
                    break;
                case 'u':
                { // \uXXXX -> UTF-8 (sans paires de substitution, suffisant ici)
                    unsigned cp = (unsigned)std::strtoul(s_.substr(p_, 4).c_str(), nullptr, 16);
                    p_ += 4;
                    if (cp < 0x80)
                        out += (char)cp;
                    else if (cp < 0x800)
                    {
                        out += (char)(0xC0 | (cp >> 6));
                        out += (char)(0x80 | (cp & 0x3F));
                    }
                    else
                    {
                        out += (char)(0xE0 | (cp >> 12));
                        out += (char)(0x80 | ((cp >> 6) & 0x3F));
                        out += (char)(0x80 | (cp & 0x3F));
                    }
                    break;
                }
                default:
                    out += e; // \" \\ \/
                }
            }
            expect('"');
            return out;
        }
    };

    std::shared_ptr<Json> parseJsonFile(const std::wstring &path, std::string &error)
    {
        std::string text;
        if (!readTextFile(path, text))
        {
            error = "cannot read " + widenToUtf8(path);
            return nullptr;
        }
        try
        {
            return JsonParser(text).parse();
        }
        catch (const std::exception &e)
        {
            error = "invalid JSON in " + widenToUtf8(path) + " (" + e.what() + ")";
            return nullptr;
        }
    }

    double numberOr(const Json *j, double fallback) { return j && j->type == Json::Number ? j->num : fallback; }

    // ---------------------------------------------------------------------------
    // Évaluateur d'expressions : + - * / ^, parenthèses, moins unaire,
    // variables (Sens, DPI, FOV, _pi) et quelques fonctions (sin, cos, tan, atan, sqrt...).
    // ---------------------------------------------------------------------------
    class Expr
    {
    public:
        Expr(const std::string &s, std::map<std::string, double> vars) : s_(s), vars_(std::move(vars)) {}
        double run()
        {
            double v = sum();
            ws();
            if (p_ != s_.size())
                throw std::runtime_error("trailing characters");
            return v;
        }

    private:
        const std::string &s_;
        std::map<std::string, double> vars_;
        size_t p_ = 0;

        void ws()
        {
            while (p_ < s_.size() && std::isspace((unsigned char)s_[p_]))
                ++p_;
        }
        bool eat(char c)
        {
            ws();
            if (p_ < s_.size() && s_[p_] == c)
            {
                ++p_;
                return true;
            }
            return false;
        }

        double sum()
        {
            double v = product();
            for (;;)
            {
                if (eat('+'))
                    v += product();
                else if (eat('-'))
                    v -= product();
                else
                    return v;
            }
        }
        double product()
        {
            double v = unary();
            for (;;)
            {
                if (eat('*'))
                    v *= unary();
                else if (eat('/'))
                    v /= unary();
                else
                    return v;
            }
        }
        // Le moins unaire s'applique après la puissance : -2^2 = -4
        double unary()
        {
            if (eat('-'))
                return -unary();
            if (eat('+'))
                return unary();
            return power();
        }
        double power()
        {
            double base = primary();
            if (eat('^'))
                return std::pow(base, unary()); // associatif à droite, 2^-1 accepté
            return base;
        }
        double primary()
        {
            if (eat('('))
            {
                double v = sum();
                if (!eat(')'))
                    throw std::runtime_error("missing )");
                return v;
            }
            ws();
            if (p_ < s_.size() && (std::isalpha((unsigned char)s_[p_]) || s_[p_] == '_'))
            {
                size_t start = p_;
                while (p_ < s_.size() && (std::isalnum((unsigned char)s_[p_]) || s_[p_] == '_'))
                    ++p_;
                std::string name = s_.substr(start, p_ - start);
                if (eat('('))
                { // fonction
                    double a = sum();
                    if (!eat(')'))
                        throw std::runtime_error("missing )");
                    if (name == "sin")
                        return std::sin(a);
                    if (name == "cos")
                        return std::cos(a);
                    if (name == "tan")
                        return std::tan(a);
                    if (name == "atan")
                        return std::atan(a);
                    if (name == "asin")
                        return std::asin(a);
                    if (name == "acos")
                        return std::acos(a);
                    if (name == "sqrt")
                        return std::sqrt(a);
                    if (name == "abs")
                        return std::fabs(a);
                    if (name == "log")
                        return std::log(a);
                    if (name == "exp")
                        return std::exp(a);
                    throw std::runtime_error("unknown function " + name);
                }
                auto it = vars_.find(name);
                if (it == vars_.end())
                    throw std::runtime_error("unknown variable " + name);
                return it->second;
            }
            const char *begin = s_.c_str() + p_;
            char *end = nullptr;
            double v = std::strtod(begin, &end);
            if (end == begin)
                throw std::runtime_error("number expected");
            p_ += end - begin;
            return v;
        }
    };

    // Cherche la formule de l'échelle `scale` dans un FovSensConfig*.json.
    std::string findFormula(const std::wstring &path, const std::string &scale)
    {
        std::string err;
        auto root = parseJsonFile(path, err);
        if (!root)
            return {};
        // Le fichier est un tableau, mais on accepte aussi un objet qui contient un tableau.
        std::vector<const Json *> entries;
        if (root->type == Json::Array)
        {
            for (auto &e : root->arr)
                entries.push_back(e.get());
        }
        else if (root->type == Json::Object)
        {
            for (auto &kv : root->obj)
                if (kv.second->type == Json::Array)
                    for (auto &e : kv.second->arr)
                        entries.push_back(e.get());
        }
        for (const Json *e : entries)
        {
            if (e->type != Json::Object)
                continue;
            const Json *name = e->get("ScaleName");
            if (!name || name->type != Json::String || name->str != scale)
                continue;
            const Json *sens = e->get("Sens");
            const Json *f = sens ? sens->get("IncrementFormula") : nullptr;
            if (f && f->type == Json::String)
                return f->str;
        }
        return {};
    }

    std::wstring regString(HKEY root, const wchar_t *key, const wchar_t *value)
    {
        wchar_t buf[MAX_PATH * 2] = {};
        DWORD size = sizeof(buf);
        if (RegGetValueW(root, key, value, RRF_RT_REG_SZ, nullptr, buf, &size) != ERROR_SUCCESS)
            return {};
        return buf;
    }

} // namespace

double evalKovaaksFormula(const std::string &formula, double sens, double dpi, double fov)
{
    try
    {
        return Expr(formula, {{"Sens", sens}, {"DPI", dpi}, {"FOV", fov}, {"_pi", 3.14159265358979323846}}).run();
    }
    catch (...)
    {
        return std::nan("");
    }
}

std::wstring findKovaaksSettingsFile()
{
    // 1) Dossier d'installation de Steam (registre)
    std::vector<std::wstring> steamDirs;
    std::wstring s = regString(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath");
    if (!s.empty())
        steamDirs.push_back(s);
    s = regString(HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Valve\\Steam", L"InstallPath");
    if (!s.empty())
        steamDirs.push_back(s);
    steamDirs.push_back(L"C:\\Program Files (x86)\\Steam");

    // 2) Bibliothèques Steam : steamapps\libraryfolders.vdf contient des lignes
    //       "path"		"E:\\SteamLibrary"
    std::vector<std::wstring> libraries;
    for (std::wstring dir : steamDirs)
    {
        for (auto &c : dir)
            if (c == L'/')
                c = L'\\';
        libraries.push_back(dir);
        std::string vdf;
        if (!readTextFile(dir + L"\\steamapps\\libraryfolders.vdf", vdf))
            continue;
        size_t pos = 0;
        while ((pos = vdf.find("\"path\"", pos)) != std::string::npos)
        {
            pos += 6;
            size_t q1 = vdf.find('"', pos);
            if (q1 == std::string::npos)
                break;
            size_t q2 = q1 + 1;
            std::string value;
            while (q2 < vdf.size() && vdf[q2] != '"')
            {
                if (vdf[q2] == '\\' && q2 + 1 < vdf.size())
                    ++q2; // "\\" -> "\"
                value += vdf[q2++];
            }
            pos = q2;
            if (!value.empty())
                libraries.push_back(utf8ToWide(value));
        }
    }

    // 3) KovaaK's dans l'une d'elles ?
    for (const auto &lib : libraries)
    {
        std::wstring path = lib + L"\\steamapps\\common\\FPSAimTrainer\\FPSAimTrainer\\Saved\\SaveGames\\PrimaryUserSettings.json";
        if (fileExists(path))
            return path;
    }
    return {};
}

KovaaksSens readKovaaksSens(const std::wstring &settingsPath)
{
    KovaaksSens out;
    auto root = parseJsonFile(settingsPath, out.error);
    if (!root)
        return out;
    if (root->type != Json::Object)
    {
        out.error = "unexpected settings format";
        return out;
    }

    const Json *floats = root->get("floatSettings");
    const Json *ints = root->get("integerSettings");
    const Json *strings = root->get("stringSettings");
    const Json *xsens = floats ? floats->getBySuffix("XSens") : nullptr;
    const Json *dpi = ints ? ints->getBySuffix("DPI") : nullptr;
    const Json *fov = floats ? floats->getBySuffix("FOV") : nullptr;
    const Json *scale = strings ? strings->getBySuffix("SensScaleString") : nullptr;

    if (!xsens || !dpi)
    {
        out.error = "sensitivity or DPI not found in the settings file";
        return out;
    }
    out.sens = numberOr(xsens, 0);
    out.dpi = (int)std::lround(numberOr(dpi, 0));
    out.fov = numberOr(fov, 103);
    out.scale = scale && scale->type == Json::String ? scale->str : "";
    if (out.sens <= 0 || out.dpi <= 0)
    {
        out.error = "invalid sensitivity or DPI in the settings file";
        return out;
    }

    // Formule de l'échelle : fichier perso d'abord (il peut redéfinir une échelle), puis officiel.
    size_t slash = settingsPath.find_last_of(L"\\/");
    std::wstring dir = slash == std::wstring::npos ? L"." : settingsPath.substr(0, slash);
    std::string formula = findFormula(dir + L"\\FovSensConfigPersonal.json", out.scale);
    if (formula.empty())
        formula = findFormula(dir + L"\\FovSensConfig.json", out.scale);

    double degPerCount = 0;
    if (!formula.empty())
        degPerCount = evalKovaaksFormula(formula, out.sens, out.dpi, out.fov);
    // Échelles "physiques" : la valeur est directement la distance pour un 360.
    if (!(degPerCount > 0))
    {
        if (out.scale == "cm/360")
            degPerCount = 360.0 * 2.54 / (out.sens * out.dpi);
        else if (out.scale == "in/360")
            degPerCount = 360.0 / (out.sens * out.dpi);
    }
    if (!(degPerCount > 0) || std::isnan(degPerCount))
    {
        out.error = "cannot convert scale \"" + out.scale + "\" to cm/360" +
                    (formula.empty() ? " (formula not found)" : " (formula: " + formula + ")");
        return out;
    }
    out.cm360 = 360.0 * 2.54 / (out.dpi * degPerCount);
    out.ok = true;
    return out;
}

// ---------------------------------------------------------------------------
// Liste des échelles de sensibilité (convertisseur jeu -> cm/360)
// ---------------------------------------------------------------------------
namespace
{
    // Ajoute à `out` les échelles d'un FovSensConfig*.json (sans doublon de nom).
    void collectScales(const std::wstring &path, std::vector<SensScale> &out)
    {
        std::string err;
        auto root = parseJsonFile(path, err);
        if (!root)
            return;
        std::vector<const Json *> entries;
        if (root->type == Json::Array)
        {
            for (auto &e : root->arr)
                entries.push_back(e.get());
        }
        else if (root->type == Json::Object)
        {
            for (auto &kv : root->obj)
                if (kv.second->type == Json::Array)
                    for (auto &e : kv.second->arr)
                        entries.push_back(e.get());
        }
        for (const Json *e : entries)
        {
            if (e->type != Json::Object)
                continue;
            const Json *name = e->get("ScaleName");
            const Json *sens = e->get("Sens");
            const Json *f = sens ? sens->get("IncrementFormula") : nullptr;
            // Les échelles sans formule de sensi (FOV uniquement) ne servent pas ici.
            if (!name || name->type != Json::String || !f || f->type != Json::String)
                continue;
            bool exists = false;
            for (const auto &s : out)
                exists = exists || s.name == name->str;
            if (!exists)
                out.push_back({name->str, f->str});
        }
    }

    bool isPhysicalScale(const std::string &name)
    {
        return name == "cm/360" || name == "in/360";
    }
}

std::vector<SensScale> loadSensScales(const std::wstring &settingsPath, bool &fromKovaaks)
{
    std::vector<SensScale> scales;
    fromKovaaks = false;
    if (!settingsPath.empty())
    {
        size_t slash = settingsPath.find_last_of(L"\\/");
        std::wstring dir = slash == std::wstring::npos ? L"." : settingsPath.substr(0, slash);
        collectScales(dir + L"\\FovSensConfigPersonal.json", scales);  // les échelles perso d'abord
        collectScales(dir + L"\\FovSensConfig.json", scales);
        fromKovaaks = !scales.empty();
    }
    if (scales.empty())
    {
        // Liste de secours si KovaaK's est introuvable (valeurs de yaw usuelles).
        scales = {
            {"Counter-Strike / Source / Apex", "Sens * 0.022"},
            {"Valorant", "Sens * 0.07"},
            {"Overwatch", "Sens * 0.0066"},
        };
    }
    // Jeux triés par ordre alphabétique (sans tenir compte de la casse),
    // puis cm/360 et in/360 tout en bas.
    std::vector<SensScale> physical;
    for (const char *name : {"cm/360", "in/360"})
    {
        auto it = std::find_if(scales.begin(), scales.end(), [&](const SensScale &s) { return s.name == name; });
        if (it != scales.end())
        {
            physical.push_back(*it);
            scales.erase(it);
        }
        else
        {
            physical.push_back({name, ""});
        }
    }
    std::sort(scales.begin(), scales.end(), [](const SensScale &a, const SensScale &b) {
        return _stricmp(a.name.c_str(), b.name.c_str()) < 0;
    });
    scales.insert(scales.end(), physical.begin(), physical.end());
    return scales;
}

double scaleToCm360(const SensScale &scale, double sens, double dpi, double fov)
{
    if (!(sens > 0) || !(dpi > 0))
        return std::nan("");
    double degPerCount = 0;
    if (!scale.formula.empty())
        degPerCount = evalKovaaksFormula(scale.formula, sens, dpi, fov);
    if (!(degPerCount > 0) && isPhysicalScale(scale.name))
        return scale.name == "cm/360" ? sens : sens * 2.54;  // la valeur EST la distance pour un 360
    if (!(degPerCount > 0))
        return std::nan("");
    return 360.0 * 2.54 / (dpi * degPerCount);
}

bool scaleUsesFov(const SensScale &scale)
{
    return scale.formula.find("FOV") != std::string::npos;
}
