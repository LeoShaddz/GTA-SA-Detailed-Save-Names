// SASaveTitle.asi - GTA San Andreas 1.0 US (PC, "compact" / HOODLUM, 14.383.616 bytes)
//
// Muda o titulo que aparece em cada slot de save na tela de Load/Save:
//   Save normal :  Ganton, Big Smoke (1%)
//   Com cheat   :  [CHEAT] Ganton, Big Smoke (1%)
// A data e a hora (e os pontilhados) continuam sendo desenhadas pelo proprio menu, a direita.
// Tudo e configuravel no SASaveTitle.ini (formato, texto/cor do aviso de cheat, tamanho maximo...).
// Nao usa CLEO: e um .asi comum (ASI Loader / Modloader).
//
// Como funciona (enderecos verificados no gta_sa.exe 1.0 US):
//   - 0x005D13E0  CGenericGameStorage::GenericSave. Na chamada em 0x005D14AE ela monta o cabecalho do save
//                 (0x138 bytes) com a funcao 0x005D1B80 (thiscall, ecx = cabecalho). O mod chama a original e,
//                 depois, reescreve o nome (cabecalho+4, 100 bytes) com o novo titulo.
//                 O cabecalho+0x90 e a flag "o jogador usou cheat" (copia de CCheat::m_bHasPlayerCheated, 0x96918C).
//   - 0x006190xx  funcao que le os 8 slots (0x00619140): copiava so 48 bytes do nome e cortava em 24 caracteres
//                 ("mov ecx,0xC" em 0x00619217 e "mov byte [ecx+0x18],0" em 0x00619235). O mod aumenta para 100 bytes
//                 (0x19 dwords) e corta so no byte 0x63, para o titulo longo aparecer inteiro.
//   - Local   : em interiores (safehouse etc.) o jogo converte a posicao para a do lado de fora, pela porta usada
//               (0x0043F150), e so entao acha a zona: o mod faz o mesmo, entao o bairro e o da porta da safehouse.
//               CTheZones::FindSmallestZoneForPosition (0x00572360, cdecl: CVector*, bool) -> CZone*;
//               CZone::GetTranslatedName (0x005720C0, thiscall) -> texto da zona (ex.: "Ganton").
//   - Missao  : a mesma chave de texto que o jogo usa no titulo original (0x00B78A00 = ultima missao concluida;
//               "ITBEG" no comeco do jogo) lida com CText::Get (0x006A0050, thiscall, this = 0x00C1B340).
//   - Progresso: igual a CStats::GetPercentageProgress (0x005591E0): stat[0] / stat[1] * 100 (0x00B79380 / 0x00B79384).
//
// Compilar (x86, MSVC):  cl /nologo /O2 /MD /LD /W3 SASaveTitle.cpp /Fe:SASaveTitle.asi /link /DLL user32.lib

#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>

static const DWORD EXE_ENTRY_RVA       = 0x424570;     // gta_sa.exe 1.0 US compact

static const DWORD ADDR_BUILD_CALL     = 0x005D14AE;   // call 0x5D1B80 dentro de GenericSave
static const DWORD ADDR_BUILD_FUNC     = 0x005D1B80;   // monta o cabecalho do save (thiscall)
static const DWORD ADDR_SLOT_COPY_CNT  = 0x00619217;   // b9 0c 00 00 00   (mov ecx,0xC)
static const DWORD ADDR_SLOT_TERM      = 0x00619235;   // c6 41 18 00      (mov byte [ecx+0x18],0)
static const DWORD ADDR_FIND_ZONE      = 0x00572360;
static const DWORD ADDR_ZONE_NAME      = 0x005720C0;
static const DWORD ADDR_OUTSIDE_POS    = 0x0043F150;   // CEntryExitManager::GetPositionRelativeToOutsideWorld(CVector*) (cdecl)
static const DWORD ADDR_THETEXT        = 0x00C1B340;
static const DWORD ADDR_TEXT_GET       = 0x006A0050;
static const DWORD ADDR_LASTMISSION    = 0x00B78A00;   // char[]: chave do texto da ultima missao concluida
static const DWORD ADDR_MISSIONPACK    = 0x00B72910;   // byte: 1 = pacote de missoes (o jogo usa "MPACKID")
static const DWORD ADDR_KEY_MPACK      = 0x0086BB1C;   // "MPACKID"
static const DWORD ADDR_KEY_BEGIN      = 0x008663B0;   // "ITBEG"
static const DWORD ADDR_PLAYER_FOCUS   = 0x00B7CD74;   // byte: indice do jogador
static const DWORD ADDR_PLAYERS        = 0x00B7CD98;   // CWorld::Players[], 0x190 bytes cada; +0 = CPlayerPed*
static const DWORD ADDR_STAT_PROGRESS  = 0x00B79380;   // float stat[0]
static const DWORD ADDR_STAT_TOTAL     = 0x00B79384;   // float stat[1]

static const int HDR_NAME_OFF   = 4;      // nome no cabecalho
static const int HDR_NAME_SIZE  = 100;    // ate cabecalho+0x68
static const int HDR_CHEAT_OFF  = 0x90;   // flag de cheat no cabecalho
static const int HDR_MAX_CHARS  = 95;     // limite duro de caracteres do titulo (inclui ~x~)

// ---------------------------------------------------------------- config / log
struct Config
{
    int  enabled;
    int  log;
    int  maxLength;
    int  decimals;
    int  cheatPos;       // 0 = aviso de cheat no comeco, 1 = no fim (antes da data)
    char fmtNormal[160];
    char fmtCheat[160];
    char cheatTag[64];
    char noMission[64];
    char noLocation[64];
    char ellipsis[8];
};

static Config  g_cfg;
static HMODULE g_hSelf = NULL;
static char    g_iniPath[MAX_PATH];
static char    g_logPath[MAX_PATH];
static DWORD   g_t0 = 0;
static bool    g_dead = false;

static void Log(const char* fmt, ...)
{
    if (!g_cfg.log || !g_logPath[0]) return;
    char buf[1024];
    va_list ap; va_start(ap, fmt);
    _vsnprintf(buf, sizeof(buf) - 1, fmt, ap);
    va_end(ap);
    buf[sizeof(buf) - 1] = 0;
    FILE* f = fopen(g_logPath, "a");
    if (f)
    {
        DWORD t = GetTickCount() - g_t0;
        fprintf(f, "[+%lu.%03lus] %s\n", (unsigned long)(t / 1000), (unsigned long)(t % 1000), buf);
        fclose(f);
    }
}

static int ReadInt(const char* sec, const char* key, int def)
{
    char buf[64];
    GetPrivateProfileStringA(sec, key, "", buf, sizeof(buf), g_iniPath);
    char* c = strstr(buf, " ;"); if (c) *c = 0;
    if (!buf[0]) return def;
    return (int)strtol(buf, NULL, 0);
}

// texto: vale tudo ate o fim da linha (sem comentario no fim da linha); remove espacos nas pontas e aspas externas
static void ReadStr(const char* sec, const char* key, const char* def, char* out, int outSize)
{
    char buf[256];
    GetPrivateProfileStringA(sec, key, def, buf, sizeof(buf), g_iniPath);
    int n = (int)strlen(buf);
    while (n > 0 && (buf[n - 1] == ' ' || buf[n - 1] == '\t' || buf[n - 1] == '\r' || buf[n - 1] == '\n')) buf[--n] = 0;
    char* p = buf;
    while (*p == ' ' || *p == '\t') p++;
    n = (int)strlen(p);
    if (n >= 2 && p[0] == '"' && p[n - 1] == '"') { p[n - 1] = 0; p++; }
    strncpy(out, p, outSize - 1);
    out[outSize - 1] = 0;
}

// A fonte do menu do jogo nao tem "[" e "]" de verdade: esses codigos aparecem como "#" e uma estrela.
// Os colchetes que o jogo desenha na tela sao os codigos de "(" e ")". Por isso o que voce escreve com
// "[" e "]" no .ini e convertido para "(" e ")" (que na tela aparecem como colchetes).
static void FixBrackets(char* s)
{
    for (; *s; s++)
    {
        if (*s == '[') *s = '(';
        else if (*s == ']') *s = ')';
    }
}

static void BuildPaths()
{
    char path[MAX_PATH] = { 0 };
    GetModuleFileNameA(g_hSelf, path, MAX_PATH);
    char* dot = strrchr(path, '.');
    if (!dot) dot = path + strlen(path);
    *dot = 0;
    strcpy(g_iniPath, path); strcat(g_iniPath, ".ini");

    char tmp[MAX_PATH] = { 0 };
    DWORD n = GetTempPathA(MAX_PATH, tmp);
    if (n > 0 && n < MAX_PATH - 32)
    {
        strcpy(g_logPath, tmp);
        if (g_logPath[strlen(g_logPath) - 1] != '\\') strcat(g_logPath, "\\");
        strcat(g_logPath, "SASaveTitle.log");
    }
}

static void LoadConfig()
{
    g_cfg.enabled   = ReadInt("Settings", "Enabled", 1);
    g_cfg.maxLength = ReadInt("Settings", "MaxLength", 40);
    g_cfg.decimals  = ReadInt("Settings", "ProgressDecimals", 0);
    g_cfg.cheatPos  = ReadInt("Format", "CheatPosition", 0);
    g_cfg.log       = ReadInt("Log", "Log", 1);
    if (g_cfg.maxLength < 8) g_cfg.maxLength = 8;
    if (g_cfg.maxLength > HDR_MAX_CHARS) g_cfg.maxLength = HDR_MAX_CHARS;
    if (g_cfg.decimals < 0) g_cfg.decimals = 0;
    if (g_cfg.decimals > 2) g_cfg.decimals = 2;
    ReadStr("Format", "Normal",     "{location}, {mission} ({progress}%)",                     g_cfg.fmtNormal, sizeof(g_cfg.fmtNormal));
    ReadStr("Format", "Cheat",      "",                                                        g_cfg.fmtCheat,  sizeof(g_cfg.fmtCheat));
    ReadStr("Format", "CheatTag",   "~r~[CHEAT]~s~",                                           g_cfg.cheatTag,  sizeof(g_cfg.cheatTag));
    ReadStr("Format", "NoMission",  "",                                                        g_cfg.noMission, sizeof(g_cfg.noMission));
    ReadStr("Format", "NoLocation", "",                                                        g_cfg.noLocation, sizeof(g_cfg.noLocation));
    ReadStr("Format", "Ellipsis",   "...",                                                     g_cfg.ellipsis,  sizeof(g_cfg.ellipsis));
    FixBrackets(g_cfg.fmtNormal);  FixBrackets(g_cfg.fmtCheat);   FixBrackets(g_cfg.cheatTag);
    FixBrackets(g_cfg.noMission);  FixBrackets(g_cfg.noLocation); FixBrackets(g_cfg.ellipsis);
}

// ---------------------------------------------------------------- funcoes do jogo
typedef void  (__thiscall* Builder_t)(void* header);
typedef char* (__thiscall* TextGet_t)(void* thisText, const char* key);
typedef void* (__cdecl*    FindZone_t)(float* pos, bool fullRelation);
typedef char* (__thiscall* ZoneName_t)(void* zone);
typedef void  (__cdecl*    OutsidePos_t)(float* pos);

static Builder_t g_origBuilder = NULL;

static const char* GetMissionText()
{
    const char* key;
    if (*(volatile BYTE*)ADDR_LASTMISSION)      key = (const char*)ADDR_LASTMISSION;
    else if (*(volatile BYTE*)ADDR_MISSIONPACK) key = (const char*)ADDR_KEY_MPACK;
    else                                        key = (const char*)ADDR_KEY_BEGIN;
    return ((TextGet_t)ADDR_TEXT_GET)((void*)ADDR_THETEXT, key);
}

// Mesma logica que o jogo usa para saber a zona do jogador (funcao em 0x00571D90): a pe, a posicao e convertida
// para a posicao "do lado de fora" com a entrada/saida (porta) que o jogador usou (0x0043F150) e so depois se procura
// a zona. Por isso, dentro de uma safehouse vale o bairro da PORTA por onde voce entrou, mesmo que o interior seja
// repetido em varias safehouses. Em veiculo usa a posicao do veiculo.
static const char* GetZoneText()
{
    BYTE idx = *(volatile BYTE*)ADDR_PLAYER_FOCUS;
    if (idx > 1) idx = 0;
    BYTE* ped = *(BYTE**)(ADDR_PLAYERS + idx * 0x190);
    if (!ped) return NULL;

    bool inVehicle = (*(DWORD*)(ped + 0x46C) & 0x100) != 0;
    BYTE* ent = inVehicle ? *(BYTE**)(ped + 0x58C) : ped;
    if (!ent) return NULL;
    BYTE* mat = *(BYTE**)(ent + 0x14);
    float* p = mat ? (float*)(mat + 0x30) : (float*)(ent + 4);
    float pos[3] = { p[0], p[1], p[2] };
    float raw[3] = { pos[0], pos[1], pos[2] };
    if (!inVehicle)
        ((OutsidePos_t)ADDR_OUTSIDE_POS)(pos);

    void* zone = ((FindZone_t)ADDR_FIND_ZONE)(pos, false);
    const char* name = zone ? ((ZoneName_t)ADDR_ZONE_NAME)(zone) : NULL;
    Log("zona: pos do jogador (%.1f, %.1f, %.1f) -> fora (%.1f, %.1f, %.1f) = \"%s\"",
        raw[0], raw[1], raw[2], pos[0], pos[1], pos[2], name ? name : "(nenhuma)");
    return name;
}

// ---------------------------------------------------------------- montagem do titulo
static void Append(char* dst, int cap, const char* s)
{
    int n = (int)strlen(dst);
    if (!s) return;
    while (*s && n < cap - 1) dst[n++] = *s++;
    dst[n] = 0;
}

static void Replace(char* s, int cap, const char* what, const char* with)
{
    char* p;
    int wl = (int)strlen(what);
    while ((p = strstr(s, what)) != NULL)
    {
        char tail[256];
        strncpy(tail, p + wl, sizeof(tail) - 1); tail[sizeof(tail) - 1] = 0;
        *p = 0;
        Append(s, cap, with);
        Append(s, cap, tail);
    }
}

static void RemoveAll(char* s, const char* what)
{
    char* p; int wl = (int)strlen(what);
    while ((p = strstr(s, what)) != NULL) memmove(p, p + wl, strlen(p + wl) + 1);
}

// arruma sobras quando uma parte esta vazia (", ," / "()" / virgula no comeco ou no fim / espacos duplos)
static void Tidy(char* s)
{
    for (int i = 0; i < 4; i++)
    {
        RemoveAll(s, "()");
        RemoveAll(s, "( %)");
        Replace(s, 256, ", ,", ",");
        Replace(s, 256, ", (", " (");
        Replace(s, 256, " ,", ",");
        Replace(s, 256, "  ", " ");
    }
    // virgula/espaco no comeco
    char* p = s;
    while (*p == ' ' || *p == ',') p++;
    if (p != s) memmove(s, p, strlen(p) + 1);
    // virgula/espaco no fim
    int n = (int)strlen(s);
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == ',')) s[--n] = 0;
}

// corta em N caracteres visiveis (os codigos ~x~ de cor nao contam), sem partir um codigo no meio
static void Truncate(char* s, int maxVisible, const char* ellipsis)
{
    int vis = 0;
    char* p = s;
    char* cut = NULL;
    int el = (int)strlen(ellipsis);
    int keep = maxVisible - el; if (keep < 1) keep = 1;
    while (*p)
    {
        if (*p == '~')
        {
            char* e = strchr(p + 1, '~');
            if (!e) break;
            p = e + 1;
            continue;
        }
        if (vis == keep) cut = p;
        vis++; p++;
    }
    if (vis > maxVisible && cut)
    {
        *cut = 0;
        strcat(s, ellipsis);
    }
}

static int VisLen(const char* s)
{
    int n = 0;
    while (*s)
    {
        if (*s == '~') { const char* e = strchr(s + 1, '~'); if (!e) break; s = e + 1; continue; }
        n++; s++;
    }
    return n;
}

static void Render(char* t, int cap, bool cheat, const char* zone, const char* mission, const char* prog)
{
    t[0] = 0;
    if (!cheat)
        Append(t, cap, g_cfg.fmtNormal);
    else if (g_cfg.fmtCheat[0])
        Append(t, cap, g_cfg.fmtCheat);                       // modelo "Cheat" escrito pelo usuario
    else if (g_cfg.cheatPos == 1) { Append(t, cap, g_cfg.fmtNormal); Append(t, cap, " {cheat}"); }   // aviso no fim
    else                          { Append(t, cap, "{cheat} ");      Append(t, cap, g_cfg.fmtNormal); }  // aviso no comeco
    Replace(t, cap, "{cheat}",    cheat ? g_cfg.cheatTag : "");
    Replace(t, cap, "{location}", zone);
    Replace(t, cap, "{mission}",  mission);
    Replace(t, cap, "{progress}", prog);
    Tidy(t);
}

static void ComposeTitle(BYTE* hdr, char* out, int cap)
{
    bool cheat = hdr[HDR_CHEAT_OFF] != 0;

    const char* mission = NULL; const char* zone = NULL;
    __try { mission = GetMissionText(); } __except (EXCEPTION_EXECUTE_HANDLER) { mission = NULL; }
    __try { zone    = GetZoneText();    } __except (EXCEPTION_EXECUTE_HANDLER) { zone    = NULL; }
    if (!mission || !mission[0]) mission = g_cfg.noMission;
    if (!zone    || !zone[0])    zone    = g_cfg.noLocation;

    float pct = 0.0f;
    float a = *(volatile float*)ADDR_STAT_PROGRESS, b = *(volatile float*)ADDR_STAT_TOTAL;
    if (b != 0.0f) pct = a / b * 100.0f;
    if (pct > 100.0f) pct = 100.0f;
    if (pct < 0.0f)   pct = 0.0f;
    char prog[32];
    if (g_cfg.decimals == 0)      _snprintf(prog, sizeof(prog) - 1, "%d", (int)pct);
    else if (g_cfg.decimals == 1) _snprintf(prog, sizeof(prog) - 1, "%.1f", (double)((int)(pct * 10.0f)) / 10.0);
    else                          _snprintf(prog, sizeof(prog) - 1, "%.2f", (double)((int)(pct * 100.0f)) / 100.0);
    prog[sizeof(prog) - 1] = 0;

    char t[256];
    Render(t, sizeof(t), cheat, zone, mission, prog);

    // titulo comprido: encurta so o nome da missao (mantem local, aviso de cheat e porcentagem)
    int excess = VisLen(t) - g_cfg.maxLength;
    if (excess > 0)
    {
        int ml = (int)strlen(mission);
        int el = (int)strlen(g_cfg.ellipsis);
        int keep = ml - excess - el;
        if (keep >= 3)
        {
            char m2[128];
            if (keep > (int)sizeof(m2) - 8) keep = (int)sizeof(m2) - 8;
            memcpy(m2, mission, keep); m2[keep] = 0;
            while (keep > 0 && m2[keep - 1] == ' ') m2[--keep] = 0;
            strcat(m2, g_cfg.ellipsis);
            Render(t, sizeof(t), cheat, zone, m2, prog);
        }
        Truncate(t, g_cfg.maxLength, g_cfg.ellipsis);    // rede de seguranca
    }

    strncpy(out, t, cap - 1);
    out[cap - 1] = 0;
    Log("titulo (%s): \"%s\"", cheat ? "CHEAT" : "normal", out);
}

// substitui a chamada original do cabecalho (thiscall, ecx = cabecalho; so o ecx e usado, sem argumentos na pilha)
static void __fastcall hkBuildHeader(void* header, void* /*edx*/)
{
    g_origBuilder(header);
    if (g_dead) return;
    __try
    {
        BYTE* hdr = (BYTE*)header;
        char title[HDR_NAME_SIZE];
        ComposeTitle(hdr, title, sizeof(title));
        memset(hdr + HDR_NAME_OFF, 0, HDR_NAME_SIZE);
        strncpy((char*)hdr + HDR_NAME_OFF, title, HDR_NAME_SIZE - 1);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        g_dead = true;
        Log("ERRO: excecao ao montar o titulo; o mod foi desativado nesta sessao (vale o titulo original).");
    }
}

// ---------------------------------------------------------------- patches
static bool PatchBytes(DWORD addr, const BYTE* expect, const BYTE* repl, int n)
{
    BYTE* p = (BYTE*)addr;
    if (memcmp(p, expect, n) != 0) return false;
    DWORD old;
    if (!VirtualProtect(p, n, PAGE_EXECUTE_READWRITE, &old)) return false;
    memcpy(p, repl, n);
    VirtualProtect(p, n, old, &old);
    FlushInstructionCache(GetCurrentProcess(), p, n);
    return true;
}

static bool InstallAll()
{
    BYTE* site = (BYTE*)ADDR_BUILD_CALL;
    if (site[0] != 0xE8) return false;
    DWORD target = ADDR_BUILD_CALL + 5 + *(int*)(site + 1);
    if (target != ADDR_BUILD_FUNC) return false;   // outro mod ja desviou, ou o exe nao e o esperado

    static const BYTE e1[5] = { 0xB9, 0x0C, 0x00, 0x00, 0x00 };
    static const BYTE r1[5] = { 0xB9, 0x19, 0x00, 0x00, 0x00 };   // 25 dwords = 100 bytes de nome
    static const BYTE e2[4] = { 0xC6, 0x41, 0x18, 0x00 };
    static const BYTE r2[4] = { 0xC6, 0x41, 0x63, 0x00 };         // termina no byte 99 (nao mais no 24)
    BYTE chk[9];
    memcpy(chk, (void*)ADDR_SLOT_COPY_CNT, 5);
    if (memcmp(chk, e1, 5) != 0 || memcmp((void*)ADDR_SLOT_TERM, e2, 4) != 0) return false;

    if (!PatchBytes(ADDR_SLOT_COPY_CNT, e1, r1, 5)) return false;
    if (!PatchBytes(ADDR_SLOT_TERM, e2, r2, 4)) return false;

    g_origBuilder = (Builder_t)ADDR_BUILD_FUNC;
    DWORD old;
    if (!VirtualProtect(site, 5, PAGE_EXECUTE_READWRITE, &old)) return false;
    *(int*)(site + 1) = (int)((DWORD)&hkBuildHeader - (ADDR_BUILD_CALL + 5));
    VirtualProtect(site, 5, old, &old);
    FlushInstructionCache(GetCurrentProcess(), site, 5);
    return true;
}

static DWORD WINAPI InstallThread(LPVOID)
{
    // se o executavel ainda nao estava pronto no momento do carregamento do .asi, tenta de novo por ~30 s
    for (int i = 0; i < 300; i++)
    {
        __try
        {
            if (InstallAll()) { Log("hooks instalados (tentativa %d).", i + 1); return 0; }
        }
        __except (EXCEPTION_EXECUTE_HANDLER) { }
        Sleep(100);
    }
    Log("ERRO: nao consegui instalar os hooks (o gta_sa.exe nao confere com o 1.0 US, ou outro mod desviou o mesmo ponto).");
    return 0;
}

static void Init()
{
    g_t0 = GetTickCount();
    BuildPaths();
    LoadConfig();

    BYTE* base = (BYTE*)GetModuleHandleA(NULL);
    IMAGE_DOS_HEADER* dos = (IMAGE_DOS_HEADER*)base;
    IMAGE_NT_HEADERS* nt = (IMAGE_NT_HEADERS*)(base + dos->e_lfanew);

    if (g_cfg.log)
    {
        FILE* f = fopen(g_logPath, "w"); if (f) fclose(f);
        SYSTEMTIME st; GetLocalTime(&st);
        Log("=== SASaveTitle.asi iniciado em %04d-%02d-%02d %02d:%02d:%02d ===", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
        Log("exe: EntryPointRVA=0x%X %s", (unsigned)nt->OptionalHeader.AddressOfEntryPoint,
            nt->OptionalHeader.AddressOfEntryPoint == EXE_ENTRY_RVA ? "(gta_sa.exe 1.0 US confere)" : "(ATENCAO: nao parece o gta_sa.exe 1.0 US)");
        Log("ini: %s (%s)", g_iniPath, GetFileAttributesA(g_iniPath) == INVALID_FILE_ATTRIBUTES ? "NAO ENCONTRADO - usando valores padrao" : "ok");
        Log("MaxLength=%d  Normal=\"%s\"  Cheat=\"%s\"", g_cfg.maxLength, g_cfg.fmtNormal, g_cfg.fmtCheat);
    }

    if (nt->OptionalHeader.AddressOfEntryPoint != EXE_ENTRY_RVA)
    {
        Log("Executavel diferente do gta_sa.exe 1.0 US: o mod NAO foi ativado.");
        return;
    }
    if (!g_cfg.enabled) { Log("Enabled=0: mod desligado."); return; }

    CreateThread(NULL, 0, InstallThread, NULL, 0, NULL);
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH)
    {
        g_hSelf = hModule;
        DisableThreadLibraryCalls(hModule);
        Init();
    }
    return TRUE;
}
