#include <windows.h>
#include <psapi.h>
#include <vector>
#include <string>
#include <sstream>
#include <fstream>
#include <iomanip>

#pragma comment(lib, "psapi.lib")

struct FeaturePatch {
    std::string name;
    bool enabled;
    std::string aob;
    std::vector<unsigned char> patchBytes;
    uintptr_t foundAddr = 0;
    std::vector<unsigned char> origBytes;
    bool active = false;
};

std::vector<FeaturePatch> g_Features;
bool g_MasterActive = true;

void WriteLog(const std::string& msg) {
    std::ofstream logFile("mh2_aob_log.txt", std::ios::app);
    if (logFile.is_open()) {
        logFile << msg << std::endl;
    }
}

std::string ToHex(uintptr_t val) {
    std::stringstream ss;
    ss << "0x" << std::uppercase << std::hex << std::setw(8) << std::setfill('0') << val;
    return ss.str();
}

std::string ReadIniString(const char* section, const char* key, const char* defVal, const char* iniPath) {
    char buf[512] = { 0 };
    GetPrivateProfileStringA(section, key, defVal, buf, sizeof(buf), iniPath);
    return std::string(buf);
}

bool ReadIniBool(const char* section, const char* key, bool defVal, const char* iniPath) {
    return GetPrivateProfileIntA(section, key, defVal ? 1 : 0, iniPath) != 0;
}

std::vector<unsigned char> ParseHexBytes(const std::string& hexStr) {
    std::vector<unsigned char> res;
    std::stringstream ss(hexStr);
    std::string word;
    while (ss >> word) {
        if (word != "?" && word != "??") {
            res.push_back(static_cast<unsigned char>(std::stoi(word, nullptr, 16)));
        }
    }
    return res;
}

uintptr_t ScanAoB(const std::string& aobPattern) {
    std::vector<int> bytes;
    std::stringstream ss(aobPattern);
    std::string word;

    while (ss >> word) {
        if (word == "?" || word == "??") {
            bytes.push_back(-1);
        } else {
            bytes.push_back(std::stoi(word, nullptr, 16));
        }
    }

    if (bytes.empty()) return 0;

    MODULEINFO modInfo = { 0 };
    HMODULE hMod = GetModuleHandleA(NULL);
    if (!GetModuleInformation(GetCurrentProcess(), hMod, &modInfo, sizeof(MODULEINFO))) {
        return 0;
    }

    uintptr_t base = (uintptr_t)modInfo.lpBaseOfDll;
    uintptr_t size = (uintptr_t)modInfo.SizeOfImage;
    size_t len = bytes.size();

    for (uintptr_t i = 0; i < size - len; i++) {
        bool found = true;
        for (size_t j = 0; j < len; j++) {
            if (bytes[j] != -1 && bytes[j] != *(unsigned char*)(base + i + j)) {
                found = false;
                break;
            }
        }
        if (found) return base + i;
    }
    return 0;
}

bool ApplyPatch(FeaturePatch& fp, bool enable) {
    if (fp.foundAddr == 0 || fp.patchBytes.empty()) return false;
    DWORD oldProtect;
    size_t len = fp.patchBytes.size();
    if (VirtualProtect((LPVOID)fp.foundAddr, len, PAGE_EXECUTE_READWRITE, &oldProtect)) {
        if (enable && !fp.active) {
            memcpy((LPVOID)fp.foundAddr, fp.patchBytes.data(), len);
            fp.active = true;
        } else if (!enable && fp.active && fp.origBytes.size() == len) {
            memcpy((LPVOID)fp.foundAddr, fp.origBytes.data(), len);
            fp.active = false;
        }
        VirtualProtect((LPVOID)fp.foundAddr, len, oldProtect, &oldProtect);
        return true;
    }
    return false;
}

void LoadConfigAndScan() {
    char iniPath[MAX_PATH] = { 0 };
    GetFullPathNameA("MH2comeback.ini", MAX_PATH, iniPath, NULL);

    int delayMs = GetPrivateProfileIntA("Settings", "ScanDelayMs", 3000, iniPath);
    Sleep(delayMs);

    g_Features = {
        {
            "God Mode & No Fall",
            ReadIniBool("Features", "GodMode", true, iniPath),
            ReadIniString("AoB_Extracted", "GodModeAoB", "D8 66 ?? D9 5E ?? D9 05 80 6E 70 01", iniPath),
            ParseHexBytes(ReadIniString("AoB_Extracted", "GodModePatch", "90 90 90 90 90 90", iniPath))
        },
        {
            "Unlimited Ammo & No Reload",
            ReadIniBool("Features", "UnlimitedAmmo", true, iniPath),
            ReadIniString("AoB_Extracted", "AmmoAoB", "FF 4E ?? 8D 5D 18 78 CE 8D 46 18 58", iniPath),
            ParseHexBytes(ReadIniString("AoB_Extracted", "AmmoPatch", "90 90 90", iniPath))
        },
        {
            "Infinite Stamina & Breath",
            ReadIniBool("Features", "InfiniteStamina", true, iniPath),
            ReadIniString("AoB_Extracted", "StaminaAoB", "D9 9E ?? ?? ?? ?? D9 86 68 05 00 00", iniPath),
            ParseHexBytes(ReadIniString("AoB_Extracted", "StaminaPatch", "90 90 90 90 90 90", iniPath))
        },
        {
            "One-Hit Kill Execution",
            ReadIniBool("Features", "OneHitKill", true, iniPath),
            ReadIniString("AoB_Extracted", "OneHitAoB", "D9 5F ?? 8B 0D FC 38 69 00 89 4C 24", iniPath),
            ParseHexBytes(ReadIniString("AoB_Extracted", "OneHitPatch", "D9 EE D9 5F", iniPath))
        },
        {
            "Shadow Invisibility (Stealth)",
            ReadIniBool("Features", "Stealth", true, iniPath),
            ReadIniString("AoB_Extracted", "StealthAoB", "89 86 ?? ?? ?? ?? 8B 4E 5C E8 55 7D", iniPath),
            ParseHexBytes(ReadIniString("AoB_Extracted", "StealthPatch", "90 90 90 90 90 90", iniPath))
        }
    };

    for (auto& fp : g_Features) {
        fp.foundAddr = ScanAoB(fp.aob);
        if (fp.foundAddr != 0) {
            fp.origBytes.resize(fp.patchBytes.size());
            memcpy(fp.origBytes.data(), (LPVOID)fp.foundAddr, fp.patchBytes.size());
            if (fp.enabled) {
                ApplyPatch(fp, true);
                WriteLog("[OK] " + fp.name + " -> AKTIF di " + ToHex(fp.foundAddr));
            } else {
                WriteLog("[READY] " + fp.name + " -> Ditemukan di " + ToHex(fp.foundAddr) + " (Nonaktif di INI)");
            }
        } else {
            WriteLog("[MISS] " + fp.name + " -> Pola AoB tidak ditemukan");
        }
    }
}

DWORD WINAPI MainThread(LPVOID lpParam) {
    std::ofstream clearLog("mh2_aob_log.txt", std::ios::trunc);
    clearLog.close();

    WriteLog("[FALL-DEBUG MH2 COMEBACK v3] Mode DXVK Safe (Tanpa GDI Flicker) dimulai...");
    LoadConfigAndScan();
    WriteLog("[INFO] Hotkey Virtual: INSERT (Toggle Semua) | F1-F5 (Toggle Fitur 1-5)");

    // Loop ringan tanpa GDI GetDC agar layar game DXVK 100% mulus tanpa kedap-kedip
    while (true) {
        if (GetAsyncKeyState(VK_INSERT) & 1) {
            g_MasterActive = !g_MasterActive;
            for (auto& fp : g_Features) {
                if (fp.foundAddr != 0) ApplyPatch(fp, g_MasterActive);
            }
            WriteLog(g_MasterActive ? "[TOGGLE] Semua Cheat DINYALAKAN (INSERT)" : "[TOGGLE] Semua Cheat DIMATIKAN (INSERT)");
        }

        int keys[5] = { VK_F1, VK_F2, VK_F3, VK_F4, VK_F5 };
        for (int i = 0; i < 5 && i < (int)g_Features.size(); i++) {
            if (GetAsyncKeyState(keys[i]) & 1) {
                if (g_Features[i].foundAddr != 0) {
                    bool nextState = !g_Features[i].active;
                    ApplyPatch(g_Features[i], nextState);
                    WriteLog("[TOGGLE] " + g_Features[i].name + (nextState ? " -> ON" : " -> OFF"));
                }
            }
        }

        Sleep(100);
    }

    return 0;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID lpReserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
        CreateThread(nullptr, 0, MainThread, hModule, 0, nullptr);
    }
    return TRUE;
}
