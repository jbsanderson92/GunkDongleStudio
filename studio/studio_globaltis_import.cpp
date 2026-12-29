/*
 * GunkDongleStudio(TM) v2.4 - Offline GlobalTIS (1998-2011 Saab 9-3 & 9-5) Extractor & Supersession Gate
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#include "studio_globaltis_import.h"
#include "studio_local_vault_ui.h"
#include "studio_sec_local.h"

#include <shlwapi.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <sstream>

namespace gd_studio {
namespace globaltis_import {

namespace {

std::mutex                            g_catMtx;
bool                                  g_catLoaded = false;
CatalogSummary                        g_catSum{};
std::vector<SpsHwSupersessionEntry>   g_catEntries;

std::wstring utf8ToWideLocal(const std::string &s) {
  if (s.empty()) return L"";
  const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
  if (n <= 0) return L"";
  std::wstring w((size_t)n, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
  return w;
}

bool fileExistsW(const std::wstring &p) {
  if (p.empty()) return false;
  const DWORD a = GetFileAttributesW(p.c_str());
  return (a != INVALID_FILE_ATTRIBUTES) && ((a & FILE_ATTRIBUTE_DIRECTORY) == 0);
}

bool dirExistsW(const std::wstring &p) {
  if (p.empty()) return false;
  const DWORD a = GetFileAttributesW(p.c_str());
  return (a != INVALID_FILE_ATTRIBUTES) && ((a & FILE_ATTRIBUTE_DIRECTORY) != 0);
}

bool isValidGlobalTisDir(const std::wstring &root) {
  if (!dirExistsW(root)) return false;
  return fileExistsW(root + L"\\jre\\bin\\java.exe") &&
         fileExistsW(root + L"\\tomcat\\lib\\jasper-jdt.jar") &&
         fileExistsW(root + L"\\tomcat\\webapps\\tis2web\\WEB-INF\\lib\\tbjdbc.jar");
}

void deleteDirectoryTreeTemp(const std::wstring &dir) {
  if (dir.empty() || !dirExistsW(dir)) return;
  WIN32_FIND_DATAW ffd{};
  HANDLE hf = FindFirstFileW((dir + L"\\*").c_str(), &ffd);
  if (hf != INVALID_HANDLE_VALUE) {
    do {
      if (wcscmp(ffd.cFileName, L".") == 0 || wcscmp(ffd.cFileName, L"..") == 0) continue;
      const std::wstring sub = dir + L"\\" + ffd.cFileName;
      if ((ffd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        deleteDirectoryTreeTemp(sub);
      } else {
        SetFileAttributesW(sub.c_str(), FILE_ATTRIBUTE_NORMAL);
        DeleteFileW(sub.c_str());
      }
    } while (FindNextFileW(hf, &ffd));
    FindClose(hf);
  }
  RemoveDirectoryW(dir.c_str());
}

bool writeTextFileUtf8(const std::wstring &path, const char *txt) {
  HANDLE hf = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr,
                          CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (hf == INVALID_HANDLE_VALUE) return false;
  const DWORD len = (DWORD)strlen(txt);
  DWORD wr = 0;
  const bool ok = WriteFile(hf, txt, len, &wr, nullptr) && (wr == len);
  CloseHandle(hf);
  return ok;
}

bool readTextFileUtf8(const std::wstring &path, std::string &out) {
  out.clear();
  HANDLE hf = CreateFileW(path.c_str(), GENERIC_READ,
                          FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                          nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (hf == INVALID_HANDLE_VALUE) return false;
  LARGE_INTEGER sz{};
  if (!GetFileSizeEx(hf, &sz) || sz.QuadPart <= 0 || sz.QuadPart > 32LL * 1024LL * 1024LL) {
    CloseHandle(hf);
    return false;
  }
  out.resize((size_t)sz.QuadPart);
  DWORD got = 0;
  const bool ok = ReadFile(hf, &out[0], (DWORD)out.size(), &got, nullptr) && (got == (DWORD)out.size());
  CloseHandle(hf);
  if (!ok) out.clear();
  return ok;
}

std::string normalizePartNum(const std::string &raw) {
  std::string out;
  for (char c : raw) {
    const unsigned char uc = (unsigned char)c;
    if (std::isalnum(uc)) out.push_back((char)std::toupper(uc));
  }
  return out;
}

std::string numericStemPartNum(const std::string &norm) {
  // Saab / GM 7-8 digit part numbers often carry 2 trailing revision letters (e.g. 12842079AA -> 12842079)
  size_t i = 0;
  while (i < norm.size() && std::isdigit((unsigned char)norm[i])) ++i;
  if (i >= 7U) return norm.substr(0, i);
  return norm;
}

std::string extractDidAsciiOrBcdPn(const uint8_t *pay, size_t len) {
  if (!pay || len == 0U) return "";
  // 1) Try printable ASCII run >= 7 chars (e.g. "12842079AA", "55565020")
  std::string ascii;
  for (size_t i = 0; i < len; ++i) {
    const uint8_t b = pay[i];
    if ((b >= '0' && b <= '9') || (b >= 'A' && b <= 'Z') || (b >= 'a' && b <= 'z')) {
      ascii.push_back((char)std::toupper(b));
    }
  }
  if (ascii.size() >= 7U && std::isdigit((unsigned char)ascii[0]) && std::isdigit((unsigned char)ascii[3])) {
    return ascii;
  }
  // 2) Try 4-byte GM big-endian binary part number (used in GBF / GMLAN $1A CB & $1A C1 on Delco/Delphi/NEC ECUs!)
  if (len >= 4U) {
    const uint32_t u32 = ((uint32_t)pay[0] << 24) | ((uint32_t)pay[1] << 16) |
                         ((uint32_t)pay[2] << 8) | (uint32_t)pay[3];
    if (u32 >= 1000000UL && u32 <= 99999999UL) {
      char buf[32]{};
      if (len >= 6U && pay[4] >= 'A' && pay[4] <= 'Z' && pay[5] >= 'A' && pay[5] <= 'Z') {
        snprintf(buf, sizeof(buf), "%u%c%c", (unsigned)u32, (char)pay[4], (char)pay[5]);
      } else {
        snprintf(buf, sizeof(buf), "%u", (unsigned)u32);
      }
      return buf;
    }
  }
  return "";
}

bool runProcessCaptureLines(const std::wstring &cmdLineStr,
                            const std::wstring &workDir,
                            std::function<void(const std::string &)> onLine,
                            DWORD &outExitCode) {
  outExitCode = (DWORD)-1;
  SECURITY_ATTRIBUTES sa{};
  sa.nLength        = sizeof(sa);
  sa.bInheritHandle = TRUE;

  HANDLE hRead = nullptr, hWrite = nullptr;
  if (!CreatePipe(&hRead, &hWrite, &sa, 0)) return false;
  SetHandleInformation(hRead, HANDLE_FLAG_INHERIT, 0);

  STARTUPINFOW si{};
  si.cb         = sizeof(si);
  si.dwFlags    = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
  si.wShowWindow= SW_HIDE;
  si.hStdOutput = hWrite;
  si.hStdError  = hWrite;
  si.hStdInput  = GetStdHandle(STD_INPUT_HANDLE);

  PROCESS_INFORMATION pi{};
  std::vector<wchar_t> cmdBuf(cmdLineStr.begin(), cmdLineStr.end());
  cmdBuf.push_back(L'\0');

  const BOOL started = CreateProcessW(
      nullptr, cmdBuf.data(), nullptr, nullptr, TRUE,
      CREATE_NO_WINDOW, nullptr,
      workDir.empty() ? nullptr : workDir.c_str(),
      &si, &pi);
  CloseHandle(hWrite);
  if (!started) {
    CloseHandle(hRead);
    return false;
  }

  std::string carry;
  char buf[2048];
  DWORD got = 0;
  while (ReadFile(hRead, buf, sizeof(buf), &got, nullptr) && got > 0) {
    carry.append(buf, got);
    size_t nl = 0;
    while ((nl = carry.find('\n')) != std::string::npos) {
      std::string line = carry.substr(0, nl);
      if (!line.empty() && line.back() == '\r') line.pop_back();
      carry.erase(0, nl + 1U);
      if (onLine && !line.empty()) onLine(line);
    }
  }
  if (!carry.empty()) {
    if (carry.back() == '\r') carry.pop_back();
    if (onLine && !carry.empty()) onLine(carry);
  }
  CloseHandle(hRead);

  WaitForSingleObject(pi.hProcess, 300000U);
  GetExitCodeProcess(pi.hProcess, &outExitCode);
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  return true;
}

std::string jsonGetStrField(const std::string &line, const char *key) {
  const std::string pat = std::string("\"") + key + "\":\"";
  const size_t p = line.find(pat);
  if (p == std::string::npos) return "";
  size_t cur = p + pat.size();
  std::string out;
  while (cur < line.size()) {
    if (line[cur] == '\\' && cur + 1U < line.size()) {
      out.push_back(line[cur + 1U]);
      cur += 2U;
    } else if (line[cur] == '"') {
      break;
    } else {
      out.push_back(line[cur++]);
    }
  }
  return out;
}

uint32_t jsonGetU32Field(const std::string &line, const char *key) {
  const std::string pat = std::string("\"") + key + "\":";
  const size_t p = line.find(pat);
  if (p == std::string::npos) return 0U;
  size_t cur = p + pat.size();
  while (cur < line.size() && (line[cur] == ' ' || line[cur] == '"')) ++cur;
  uint32_t v = 0U;
  while (cur < line.size() && std::isdigit((unsigned char)line[cur])) {
    v = v * 10U + (uint32_t)(line[cur] - '0');
    ++cur;
  }
  return v;
}

bool loadCatalogLocked() {
  g_catLoaded = true;
  g_catEntries.clear();
  g_catSum = CatalogSummary{};
  g_catSum.catalog_path    = getCatalogJsonPath(false);
  g_catSum.global_tis_root = detectLocalGlobalTisRoot();

  std::string txt;
  if (g_catSum.catalog_path.empty() || !readTextFileUtf8(g_catSum.catalog_path, txt)) {
    return false;
  }

  std::istringstream iss(txt);
  std::string line;
  while (std::getline(iss, line)) {
    if (line.find("\"package_count\":") != std::string::npos) {
      g_catSum.package_count = jsonGetU32Field(line, "package_count");
      g_catSum.hw_pn_count   = jsonGetU32Field(line, "hw_pn_count");
      g_catSum.blob_count    = jsonGetU32Field(line, "blob_count");
      const uint32_t minY    = jsonGetU32Field(line, "min_year");
      const uint32_t maxY    = jsonGetU32Field(line, "max_year");
      if (minY > 0U) g_catSum.min_year = (uint16_t)minY;
      if (maxY > 0U) g_catSum.max_year = (uint16_t)maxY;
    } else if (line.find("\"hw_pn\":\"") != std::string::npos) {
      SpsHwSupersessionEntry e{};
      e.hw_pn          = normalizePartNum(jsonGetStrField(line, "hw_pn"));
      e.controller     = jsonGetStrField(line, "controller");
      e.latest_ecuid   = jsonGetU32Field(line, "latest_ecuid");
      e.release_date   = jsonGetU32Field(line, "release_date");
      e.latest_sw_pn   = normalizePartNum(jsonGetStrField(line, "latest_sw"));
      e.zip_file_name  = utf8ToWideLocal(jsonGetStrField(line, "zip_file"));
      e.models         = jsonGetStrField(line, "models");
      e.min_year       = (uint16_t)jsonGetU32Field(line, "min_year");
      e.max_year       = (uint16_t)jsonGetU32Field(line, "max_year");
      const std::string swCsv = jsonGetStrField(line, "sw_list");
      std::istringstream ss(swCsv);
      std::string tok;
      while (std::getline(ss, tok, ';')) {
        const std::string nt = normalizePartNum(tok);
        if (!nt.empty()) e.latest_sw_list.push_back(nt);
      }
      if (e.latest_sw_list.empty() && !e.latest_sw_pn.empty()) {
        e.latest_sw_list.push_back(e.latest_sw_pn);
      }
      if (!e.hw_pn.empty()) {
        g_catEntries.push_back(std::move(e));
      }
    }
  }
  if (g_catSum.hw_pn_count == 0U) g_catSum.hw_pn_count = (uint32_t)g_catEntries.size();
  g_catSum.loaded = !g_catEntries.empty() || (g_catSum.package_count > 0U);
  return g_catSum.loaded;
}

// Read-only Java 1.5/1.6 GlobalTIS Transbase SPS Extractor (SELECT queries ONLY; never modifies GlobalTIS)
static const char *kJavaGlobalTisExtractorSrc = R"JAVA(
import java.io.*;
import java.sql.*;
import java.util.*;
import java.util.zip.*;

public class GunkGtExtract {
    static class ModItem {
        int order;
        int modId;
        int modType;
        String name;
    }
    static class EcuMeta {
        String dbTag;
        int ecuId;
        int releaseDate;
        int minYear = 9999;
        int maxYear = 0;
        String ctrlShort = "ECU";
        String ctrlDesc = "Controller";
        Set models = new LinkedHashSet();
        Set hwPns = new LinkedHashSet();
        Set swPns = new LinkedHashSet();
        List mods = new ArrayList();
        String zipName = "";
    }
    static class HwBest {
        String hwPn;
        EcuMeta best;
    }

    static String cleanToken(String s) {
        if (s == null) return "";
        StringBuilder sb = new StringBuilder();
        for (int i = 0; i < s.length(); i++) {
            char c = s.charAt(i);
            if ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_' || c == '-') {
                sb.append(Character.toUpperCase(c));
            }
        }
        return sb.toString();
    }

    static String escJson(String s) {
        if (s == null) return "";
        return s.replace("\\", "\\\\").replace("\"", "\\\"");
    }

    static byte[] unpackBlob(byte[] raw) throws IOException {
        if (raw == null || raw.length == 0) return new byte[0];
        if (raw.length >= 2 && (raw[0] & 0xFF) == 0x1F && (raw[1] & 0xFF) == 0x8B) {
            GZIPInputStream gz = new GZIPInputStream(new ByteArrayInputStream(raw));
            ByteArrayOutputStream bos = new ByteArrayOutputStream(raw.length * 2);
            byte[] buf = new byte[16384];
            int n;
            while ((n = gz.read(buf)) > 0) bos.write(buf, 0, n);
            gz.close();
            return bos.toByteArray();
        }
        return raw;
    }

    static void extractDb(String dbName, boolean isGlobalA, String user, String pwd,
                          File outDir, Map allEcus, Map hwMap, int[] stats) {
        Connection c = null;
        try {
            c = DriverManager.getConnection("jdbc:transbase://localhost:5024/" + dbName, user, pwd);
        } catch (Exception e) {
            return;
        }
        try {
            Map modelNames = new HashMap();
            Statement st = c.createStatement();
            ResultSet rs = st.executeQuery("SELECT MODELCODE, LANGUAGEID, DESCRIPTION FROM SPS_ModelDescription");
            while (rs.next()) {
                int mc = rs.getInt(1);
                String lang = String.valueOf(rs.getString(2)).trim();
                String desc = String.valueOf(rs.getString(3)).trim();
                if (!modelNames.containsKey(Integer.valueOf(mc)) || lang.startsWith("en_")) {
                    modelNames.put(Integer.valueOf(mc), desc);
                }
            }
            rs.close();

            Map yearMap = new HashMap();
            rs = st.executeQuery("SELECT MODELYEARCODE, MODELYEAR FROM SPS_ModelYear");
            while (rs.next()) {
                try {
                    int y = Integer.parseInt(String.valueOf(rs.getString(2)).trim());
                    yearMap.put(Integer.valueOf(rs.getInt(1)), Integer.valueOf(y));
                } catch (Exception ig) {}
            }
            rs.close();

            Map ctrlShortMap = new HashMap();
            Map ctrlDescMap = new HashMap();
            rs = st.executeQuery("SELECT CONTROLLERID, LANGUAGEID, DESCRIPTION, SHORTDESCR FROM SPS_Controller");
            while (rs.next()) {
                Integer cid = Integer.valueOf(rs.getInt(1));
                String lang = String.valueOf(rs.getString(2)).trim();
                if (!ctrlShortMap.containsKey(cid) || lang.startsWith("en_")) {
                    ctrlDescMap.put(cid, String.valueOf(rs.getString(3)).trim());
                    ctrlShortMap.put(cid, cleanToken(rs.getString(4)));
                }
            }
            rs.close();

            Map fnToCtrl = new HashMap();
            if (!isGlobalA) {
                rs = st.executeQuery("SELECT FUNCTIONID, CONTROLLERID FROM SPS_Function");
                while (rs.next()) {
                    fnToCtrl.put(Integer.valueOf(rs.getInt(1)), Integer.valueOf(rs.getInt(2)));
                }
                rs.close();
            }

            Map dbEcus = new LinkedHashMap();
            String vSql = isGlobalA
                ? "SELECT v.MODELCODE, v.MODELYEARCODE, v.CONTROLLERID, cfg.ECUID FROM SPS_Vehicle v, SPS_Configuration cfg WHERE v.VEHICLEID = cfg.VEHICLEID AND v.SALESMAKECODE = 5246"
                : "SELECT v.MODELCODE, v.MODELYEARCODE, v.FUNCTIONID, cfg.ECUID FROM SPS_Vehicle v, SPS_Configuration cfg WHERE v.VEHICLEID = cfg.VEHICLEID AND v.MODELCODE IN (2, 3, 25)";
            rs = st.executeQuery(vSql);
            while (rs.next()) {
                int mc = rs.getInt(1);
                int myc = rs.getInt(2);
                int fc = rs.getInt(3);
                int ecuid = rs.getInt(4);
                Integer yrObj = (Integer) yearMap.get(Integer.valueOf(myc));
                int yr = (yrObj != null) ? yrObj.intValue() : 0;
                if (yr != 0 && (yr < 1998 || yr > 2011)) continue;

                Integer eidObj = Integer.valueOf(ecuid);
                EcuMeta em = (EcuMeta) dbEcus.get(eidObj);
                if (em == null) {
                    em = new EcuMeta();
                    em.dbTag = isGlobalA ? "GA" : "SB";
                    em.ecuId = ecuid;
                    dbEcus.put(eidObj, em);
                }
                if (yr >= 1998 && yr <= 2011) {
                    if (yr < em.minYear) em.minYear = yr;
                    if (yr > em.maxYear) em.maxYear = yr;
                }
                String mName = (String) modelNames.get(Integer.valueOf(mc));
                if (mName != null && mName.length() > 0) em.models.add(mName);
                Integer cid = isGlobalA ? Integer.valueOf(fc) : (Integer) fnToCtrl.get(Integer.valueOf(fc));
                if (cid != null) {
                    String cs = (String) ctrlShortMap.get(cid);
                    String cd = (String) ctrlDescMap.get(cid);
                    if (cs != null && cs.length() > 0) em.ctrlShort = cs;
                    if (cd != null && cd.length() > 0) em.ctrlDesc = cd;
                }
            }
            rs.close();
            if (dbEcus.isEmpty()) {
                st.close();
                return;
            }

            rs = st.executeQuery("SELECT ECUID, RELEASEDATE, VALIDFROM, VALIDTO FROM SPS_ECUDescription");
            while (rs.next()) {
                EcuMeta em = (EcuMeta) dbEcus.get(Integer.valueOf(rs.getInt(1)));
                if (em == null) continue;
                try { em.releaseDate = Integer.parseInt(String.valueOf(rs.getString(2)).trim()); } catch (Exception ig) {}
                if (em.minYear > 2050) {
                    try { em.minYear = Integer.parseInt(String.valueOf(rs.getString(3)).trim()); } catch (Exception ig) { em.minYear = 1998; }
                    try { em.maxYear = Integer.parseInt(String.valueOf(rs.getString(4)).trim()); } catch (Exception ig) { em.maxYear = 2011; }
                }
            }
            rs.close();

            rs = st.executeQuery("SELECT ECUID, IDENTVALUE FROM SPS_ECUSoftware");
            while (rs.next()) {
                EcuMeta em = (EcuMeta) dbEcus.get(Integer.valueOf(rs.getInt(1)));
                if (em == null) continue;
                String sw = cleanToken(rs.getString(2));
                if (sw.length() >= 4) em.swPns.add(sw);
            }
            rs.close();

            rs = st.executeQuery("SELECT h.ECUID, d.HWNAME FROM SPS_Hardware h, SPS_HWDescription d WHERE h.HWID = d.HWID");
            while (rs.next()) {
                EcuMeta em = (EcuMeta) dbEcus.get(Integer.valueOf(rs.getInt(1)));
                if (em == null) continue;
                String hw = cleanToken(rs.getString(2));
                if (hw.length() >= 4) em.hwPns.add(hw);
            }
            rs.close();

            Set neededBlobs = new HashSet();
            rs = st.executeQuery("SELECT ECUID, MODULEID, MODULEORDER, MODULETYPE, MODULENAME FROM SPS_Modules ORDER BY ECUID, MODULEORDER, MODULEID");
            while (rs.next()) {
                EcuMeta em = (EcuMeta) dbEcus.get(Integer.valueOf(rs.getInt(1)));
                if (em == null) continue;
                ModItem mi = new ModItem();
                mi.modId = rs.getInt(2);
                mi.order = rs.getInt(3);
                mi.modType = rs.getInt(4);
                mi.name = String.valueOf(rs.getString(5)).trim();
                em.mods.add(mi);
                neededBlobs.add(Integer.valueOf(mi.modId));
            }
            rs.close();

            Map blobCache = new HashMap();
            if (!neededBlobs.isEmpty()) {
                rs = st.executeQuery("SELECT MODULEID, MODULEBLOB FROM SPS_Blobs");
                while (rs.next()) {
                    Integer mid = Integer.valueOf(rs.getInt(1));
                    if (!neededBlobs.contains(mid)) continue;
                    byte[] raw = rs.getBytes(2);
                    if (raw != null && raw.length > 0) {
                        blobCache.put(mid, unpackBlob(raw));
                    }
                }
                rs.close();
            }
            stats[2] += blobCache.size();
            st.close();

            int total = dbEcus.size();
            int idx = 0;
            Iterator it = dbEcus.values().iterator();
            while (it.hasNext()) {
                EcuMeta em = (EcuMeta) it.next();
                idx++;
                if (em.mods.isEmpty()) continue;
                if (em.minYear > 2050) { em.minYear = 1998; em.maxYear = 2011; }
                if (em.maxYear < em.minYear) em.maxYear = em.minYear;

                String primarySw = "";
                if (!em.swPns.isEmpty()) primarySw = (String) em.swPns.iterator().next();
                if (primarySw.length() == 0 && !em.mods.isEmpty()) {
                    primarySw = cleanToken(((ModItem) em.mods.get(0)).name);
                }
                String ctrl = (em.ctrlShort != null && em.ctrlShort.length() > 0) ? em.ctrlShort : "ECU";
                em.zipName = "SAAB_" + ctrl + "_" + (isGlobalA ? "GA" : "") + "ECU" + em.ecuId + "_" + primarySw + "_" + em.minYear + "-" + em.maxYear + ".zip";

                File zf = new File(outDir, em.zipName);
                boolean wrote = false;
                if (!zf.exists() || zf.length() < 64L) {
                    int validEntryCnt = 0;
                    for (int m = 0; m < em.mods.size(); m++) {
                        ModItem mi = (ModItem) em.mods.get(m);
                        if (blobCache.containsKey(Integer.valueOf(mi.modId))) validEntryCnt++;
                    }
                    if (validEntryCnt > 0) {
                        ZipOutputStream zos = new ZipOutputStream(new BufferedOutputStream(new FileOutputStream(zf)));
                        Set usedNames = new HashSet();
                        for (int m = 0; m < em.mods.size(); m++) {
                            ModItem mi = (ModItem) em.mods.get(m);
                            byte[] data = (byte[]) blobCache.get(Integer.valueOf(mi.modId));
                            if (data == null || data.length == 0) continue;
                            String baseName = mi.name.replace('\\', '_').replace('/', '_');
                            if (baseName.length() == 0) baseName = "MOD" + mi.modId + ".gbf";
                            String ordStr = (mi.order < 10 ? "0" : "") + mi.order;
                            String entName = ordStr + "_MOD" + mi.modId + "_" + baseName;
                            if (!usedNames.add(entName)) entName = ordStr + "_MOD" + mi.modId + "_" + m + "_" + baseName;
                            ZipEntry ze = new ZipEntry(entName);
                            zos.putNextEntry(ze);
                            zos.write(data);
                            zos.closeEntry();
                            if (em.swPns.isEmpty()) {
                                int dot = baseName.lastIndexOf('.');
                                String stem = cleanToken(dot > 0 ? baseName.substring(0, dot) : baseName);
                                if (stem.length() >= 4) em.swPns.add(stem);
                            }
                        }
                        String man = "{\n  \"ecuid\": " + em.ecuId + ",\n  \"controller\": \"" + escJson(ctrl) +
                                     "\",\n  \"release_date\": " + em.releaseDate +
                                     ",\n  \"years\": \"" + em.minYear + "-" + em.maxYear + "\"\n}\n";
                        zos.putNextEntry(new ZipEntry("manifest.json"));
                        zos.write(man.getBytes("UTF-8"));
                        zos.closeEntry();
                        zos.close();
                        wrote = true;
                    }
                } else {
                    wrote = true;
                }

                if (wrote) {
                    stats[0]++;
                    allEcus.put(em.dbTag + "_" + em.ecuId, em);
                    Iterator hwIt = em.hwPns.iterator();
                    while (hwIt.hasNext()) {
                        String hw = (String) hwIt.next();
                        HwBest cur = (HwBest) hwMap.get(hw);
                        if (cur == null || em.releaseDate > cur.best.releaseDate ||
                            (em.releaseDate == cur.best.releaseDate && em.ecuId > cur.best.ecuId)) {
                            HwBest nb = new HwBest();
                            nb.hwPn = hw;
                            nb.best = em;
                            hwMap.put(hw, nb);
                        }
                    }
                }

                if ((idx % 25) == 0 || idx == total) {
                    int pct = (isGlobalA ? 85 : 10) + ((idx * (isGlobalA ? 12 : 75)) / Math.max(1, total));
                    System.out.println("PROGRESS|" + pct + "|Extracted " + stats[0] + " Saab SPS .zip packages (" + dbName + " " + idx + "/" + total + ")...");
                    System.out.flush();
                }
            }
        } catch (Exception e) {
            System.out.println("WARN|" + dbName + "|" + e.getMessage());
        } finally {
            try { c.close(); } catch (Exception ig) {}
        }
    }

    public static void main(String[] args) throws Exception {
        if (args.length < 2) {
            System.out.println("ERR|Missing output directory arguments");
            System.exit(2);
        }
        File outDir = new File(args[0]);
        File catFile = new File(args[1]);
        outDir.mkdirs();

        String user = "tbadmin";
        String pwd = "dgs";
        Class.forName("transbase.jdbc.Driver");

        System.out.println("PROGRESS|8|Querying offline GlobalTIS Saab 1998-2011 Transbase SPS databases (read-only)...");
        System.out.flush();

        Map allEcus = new LinkedHashMap();
        Map hwMap = new TreeMap();
        int[] stats = new int[3]; // [0]=pkgs, [1]=hws, [2]=blobs

        extractDb("t2w_spssbdb", false, user, pwd, outDir, allEcus, hwMap, stats);
        extractDb("t2w_spsgadb", true,  user, pwd, outDir, allEcus, hwMap, stats);
        stats[1] = hwMap.size();

        PrintWriter pw = new PrintWriter(new OutputStreamWriter(new FileOutputStream(catFile), "UTF-8"));
        pw.println("{");
        pw.println("  \"meta\": {\"package_count\":" + stats[0] + ", \"hw_pn_count\":" + stats[1] + ", \"blob_count\":" + stats[2] + ", \"min_year\":1998, \"max_year\":2011},");
        pw.println("  \"hardware_supersessions\": [");
        int hIdx = 0;
        Iterator hit = hwMap.values().iterator();
        while (hit.hasNext()) {
            HwBest hb = (HwBest) hit.next();
            hIdx++;
            EcuMeta em = hb.best;
            String primarySw = em.swPns.isEmpty() ? "" : (String) em.swPns.iterator().next();
            StringBuilder swCsv = new StringBuilder();
            Iterator sit = em.swPns.iterator();
            while (sit.hasNext()) {
                if (swCsv.length() > 0) swCsv.append(';');
                swCsv.append((String) sit.next());
            }
            StringBuilder modCsv = new StringBuilder();
            Iterator mit = em.models.iterator();
            while (mit.hasNext()) {
                if (modCsv.length() > 0) modCsv.append(" / ");
                modCsv.append((String) mit.next());
            }
            String comma = (hIdx < hwMap.size()) ? "," : "";
            pw.println("    {\"hw_pn\":\"" + escJson(hb.hwPn) + "\",\"controller\":\"" + escJson(em.ctrlShort) +
                       "\",\"latest_ecuid\":" + em.ecuId + ",\"release_date\":" + em.releaseDate +
                       ",\"latest_sw\":\"" + escJson(primarySw) + "\",\"sw_list\":\"" + escJson(swCsv.toString()) +
                       "\",\"zip_file\":\"" + escJson(em.zipName) + "\",\"models\":\"" + escJson(modCsv.toString()) +
                       "\",\"min_year\":" + em.minYear + ",\"max_year\":" + em.maxYear + "}" + comma);
        }
        pw.println("  ]");
        pw.println("}");
        pw.close();

        System.out.println("DONE|" + stats[0] + "|" + stats[1] + "|" + stats[2]);
        System.out.flush();
    }
}
)JAVA";

} // namespace

std::wstring detectLocalGlobalTisRoot(const std::wstring &preferredHint) {
  if (!preferredHint.empty() && isValidGlobalTisDir(preferredHint)) {
    return preferredHint;
  }
  const wchar_t *kCandidates[] = {
    L"C:\\Program Files (x86)\\GlobalTIS",
    L"C:\\GlobalTIS",
    L"C:\\Program Files\\GlobalTIS",
    L"D:\\Program Files (x86)\\GlobalTIS",
    L"D:\\GlobalTIS"
  };
  for (const wchar_t *c : kCandidates) {
    if (isValidGlobalTisDir(c)) return c;
  }
  return L"";
}

std::wstring getCatalogJsonPath(bool createDirs) {
  const std::wstring pkgDir = local_vault_ui::getLocalPackagesDir(createDirs);
  if (pkgDir.empty()) return L"";
  return pkgDir + L"\\saab_1998_2011_catalog.json";
}

bool extractAllSaab1998To2011FromGlobalTis(const std::wstring &globalTisRootOrEmpty,
                                           ExtractProgressFn onProgress,
                                           CatalogSummary &outSummary,
                                           std::wstring &outMessage) {
  const std::wstring gtRoot = detectLocalGlobalTisRoot(globalTisRootOrEmpty);
  if (gtRoot.empty()) {
    outMessage = L"Local GlobalTIS installation not found (checked C:\\Program Files (x86)\\GlobalTIS). Click [LOCATE INSTALLED TIS...] first.";
    return false;
  }

  if (onProgress) onProgress(3, L"Passively caching GlobalTIS SAS/SPS 1998\u20132011 security step tables...");
  (void)sec_local::ingestLocalSourcePath(gtRoot + L"\\tomcat\\webapps\\tis2web\\sas\\client\\sas-nativelibs.jar", nullptr);
  (void)sec_local::ingestLocalSourcePath(gtRoot + L"\\tomcat\\webapps\\tis2web\\sps\\download\\sps-nativelibs.jar", nullptr);
  (void)sec_local::ensureLocalVaultReady(true, nullptr);

  const std::wstring pkgDir  = local_vault_ui::getLocalPackagesDir(true);
  const std::wstring catPath = getCatalogJsonPath(true);
  if (pkgDir.empty() || catPath.empty()) {
    outMessage = L"Could not create %LOCALAPPDATA%\\GunkDongleStudio\\Packages directory.";
    return false;
  }

  wchar_t tmpBase[MAX_PATH]{};
  if (GetTempPathW(MAX_PATH, tmpBase) == 0) {
    outMessage = L"GetTempPathW failed while staging transient GlobalTIS reader.";
    return false;
  }
  wchar_t tmpDirBuf[MAX_PATH]{};
  swprintf(tmpDirBuf, MAX_PATH, L"%lsgunk_gt_extract_%u_%u",
           tmpBase, (unsigned)GetCurrentProcessId(), (unsigned)GetTickCount());
  const std::wstring tmpDir = tmpDirBuf;
  CreateDirectoryW(tmpDir.c_str(), nullptr);

  const std::wstring javaSrcPath = tmpDir + L"\\GunkGtExtract.java";
  if (!writeTextFileUtf8(javaSrcPath, kJavaGlobalTisExtractorSrc)) {
    deleteDirectoryTreeTemp(tmpDir);
    outMessage = L"Failed writing transient GlobalTIS Java reader source.";
    return false;
  }

  const std::wstring javaExe = gtRoot + L"\\jre\\bin\\java.exe";
  const std::wstring jdtJar  = gtRoot + L"\\tomcat\\lib\\jasper-jdt.jar";
  const std::wstring tbJar   = gtRoot + L"\\tomcat\\webapps\\tis2web\\WEB-INF\\lib\\tbjdbc.jar";

  if (onProgress) onProgress(5, L"Compiling read-only GlobalTIS Transbase extractor...");
  DWORD compExit = (DWORD)-1;
  std::string compErr;
  const std::wstring compCmd = L"\"" + javaExe + L"\" -cp \"" + jdtJar + L";" + tbJar +
                               L"\" org.eclipse.jdt.internal.compiler.batch.Main -1.5 -nowarn \"" + javaSrcPath + L"\"";
  if (!runProcessCaptureLines(compCmd, tmpDir, [&](const std::string &ln) {
        if (ln.find("ERROR") != std::string::npos) compErr += ln + " ";
      }, compExit) || !fileExistsW(tmpDir + L"\\GunkGtExtract.class")) {
    deleteDirectoryTreeTemp(tmpDir);
    outMessage = L"GlobalTIS JDT batch compilation failed: " + utf8ToWideLocal(compErr);
    return false;
  }

  DWORD runExit = (DWORD)-1;
  uint32_t donePkgs = 0, doneHws = 0, doneBlobs = 0;
  bool gotDone = false;
  std::string lastErrLine;

  const std::wstring runCmd = L"\"" + javaExe + L"\" -Xmx512m -cp \"" + tmpDir + L";" + tbJar +
                              L"\" GunkGtExtract \"" + pkgDir + L"\" \"" + catPath + L"\"";
  const bool ranOk = runProcessCaptureLines(runCmd, tmpDir, [&](const std::string &ln) {
    if (ln.rfind("PROGRESS|", 0) == 0) {
      const size_t p1 = ln.find('|', 9);
      if (p1 != std::string::npos) {
        const int pct = std::clamp(std::atoi(ln.substr(9, p1 - 9).c_str()), 0, 99);
        const std::wstring stg = utf8ToWideLocal(ln.substr(p1 + 1U));
        if (onProgress) onProgress(pct, stg);
      }
    } else if (ln.rfind("DONE|", 0) == 0) {
      unsigned p = 0, h = 0, b = 0;
      if (sscanf(ln.c_str() + 5, "%u|%u|%u", &p, &h, &b) >= 2) {
        donePkgs  = p;
        doneHws   = h;
        doneBlobs = b;
        gotDone   = true;
      }
    } else if (ln.rfind("ERR|", 0) == 0 || ln.find("Exception") != std::string::npos) {
      lastErrLine = ln;
    }
  }, runExit);

  deleteDirectoryTreeTemp(tmpDir);

  if (!ranOk || runExit != 0 || !gotDone || donePkgs == 0U) {
    outMessage = L"GlobalTIS Transbase query returned 0 packages \u2014 verify GLOBALTISTB Windows service (localhost:5024) is running. "
               + utf8ToWideLocal(lastErrLine);
    return false;
  }

  {
    std::lock_guard<std::mutex> lk(g_catMtx);
    (void)loadCatalogLocked();
    outSummary = g_catSum;
  }

  if (onProgress) onProgress(100, L"GlobalTIS 1998\u20132011 Extraction Complete!");
  wchar_t msg[260];
  swprintf(msg, 260,
           L"Extracted %u Saab 1998\u20132011 SPS .zip packages (%u HW supersessions, %u blobs) + cached offline $27 vault!",
           (unsigned)donePkgs, (unsigned)doneHws, (unsigned)doneBlobs);
  outMessage = msg;
  return true;
}

CatalogSummary queryCatalogSummary(bool forceReload) {
  std::lock_guard<std::mutex> lk(g_catMtx);
  if (!g_catLoaded || forceReload) {
    (void)loadCatalogLocked();
  }
  return g_catSum;
}

bool lookupLatestSpsForHardwarePn(const std::string &rawHwPn,
                                  SpsHwSupersessionEntry &outEntry) {
  const std::string norm = normalizePartNum(rawHwPn);
  if (norm.size() < 4U) return false;
  const std::string stem = numericStemPartNum(norm);

  std::lock_guard<std::mutex> lk(g_catMtx);
  if (!g_catLoaded) {
    (void)loadCatalogLocked();
  }
  for (const auto &e : g_catEntries) {
    if (e.hw_pn == norm) {
      outEntry = e;
      return true;
    }
  }
  for (const auto &e : g_catEntries) {
    if (numericStemPartNum(e.hw_pn) == stem) {
      outEntry = e;
      return true;
    }
  }
  return false;
}

bool probeLiveModuleHwAndSwPn(DongleSession &session,
                              uint8_t bus,
                              uint32_t txId,
                              uint32_t rxId,
                              std::string &outHwPn,
                              std::string &outSwPn) {
  outHwPn.clear();
  outSwPn.clear();
  if (!session.isConnected()) return false;

  auto queryDid = [&](uint8_t did) -> std::string {
    const uint8_t req[2] = {0x1AU, did};
    std::vector<uint8_t> rx;
    uint8_t nrc = 0;
    if (!session.transceiveHwIsotp(bus, txId, rxId, req, 2U, rx, 320U, true, &nrc)) return "";
    if (rx.size() <= 2U || rx[0] != 0x5AU || rx[1] != did) return "";
    return extractDidAsciiOrBcdPn(rx.data() + 2U, rx.size() - 2U);
  };

  // GMLAN / KWP2000 Hardware Part Number DIDs: $1A CB (primary), $1A 91 / $1A 97 (fallback)
  outHwPn = queryDid(0xCBU);
  if (outHwPn.empty()) outHwPn = queryDid(0x91U);
  if (outHwPn.empty()) outHwPn = queryDid(0x97U);

  // GMLAN / KWP2000 Software / Calibration Part Number DIDs: $1A C1 (primary), $1A 95 / $1A C2 (fallback)
  outSwPn = queryDid(0xC1U);
  if (outSwPn.empty()) outSwPn = queryDid(0x95U);
  if (outSwPn.empty()) outSwPn = queryDid(0xC2U);

  return !outHwPn.empty() || !outSwPn.empty();
}

SpsGateDecision evaluateLatestOemSpsGate(HWND hwnd,
                                         const std::wstring &moduleTitle,
                                         const std::string &liveHwPn,
                                         const std::string &liveSwPn,
                                         bool canOnePassGunkMod,
                                         std::function<void(bool)> modalGuard,
                                         SpsHwSupersessionEntry &outLatestEntry,
                                         std::wstring &outLatestZipFullPath) {
  outLatestEntry = SpsHwSupersessionEntry{};
  outLatestZipFullPath.clear();

  const std::string normHw = normalizePartNum(liveHwPn);
  const std::string normSw = normalizePartNum(liveSwPn);
  if (normHw.empty() || normSw.empty()) {
    return SpsGateDecision::PROCEED_NORMAL;
  }

  SpsHwSupersessionEntry latest{};
  if (!lookupLatestSpsForHardwarePn(normHw, latest) || latest.latest_sw_pn.empty()) {
    return SpsGateDecision::PROCEED_NORMAL;
  }

  // Check if live SW matches any SW PN in the latest supersession package (exact or 7-8 digit stem)
  const std::string liveSwStem = numericStemPartNum(normSw);
  for (const auto &cand : latest.latest_sw_list) {
    if (cand == normSw || (!liveSwStem.empty() && numericStemPartNum(cand) == liveSwStem && cand == normSw)) {
      return SpsGateDecision::PROCEED_NORMAL;
    }
  }
  if (numericStemPartNum(latest.latest_sw_pn) == liveSwStem && latest.latest_sw_pn.size() == liveSwStem.size()) {
    return SpsGateDecision::PROCEED_NORMAL;
  }

  const std::wstring pkgDir = local_vault_ui::getLocalPackagesDir(false);
  const std::wstring zPath  = (!pkgDir.empty() && !latest.zip_file_name.empty())
                                  ? (pkgDir + L"\\" + latest.zip_file_name)
                                  : L"";
  if (zPath.empty() || !fileExistsW(zPath)) {
    return SpsGateDecision::PROCEED_NORMAL;
  }

  outLatestEntry       = latest;
  outLatestZipFullPath = zPath;

  std::wstring prompt = L"OUTDATED FACTORY FIRMWARE DETECTED\n\n";
  prompt += L"Target Module:   " + moduleTitle + L"\n";
  prompt += L"Hardware ($1A CB):  " + utf8ToWideLocal(normHw) + L"\n";
  prompt += L"Current SW ($1A C1): " + utf8ToWideLocal(normSw) + L"\n";
  prompt += L"Latest OEM SPS SW:  " + utf8ToWideLocal(latest.latest_sw_pn);
  if (latest.release_date > 0U) {
    wchar_t dbuf[32];
    swprintf(dbuf, 32, L"  (Rel %u)", (unsigned)latest.release_date);
    prompt += dbuf;
  }
  prompt += L"\nLocal SPS Package:  " + latest.zip_file_name + L"\n\n";

  if (canOnePassGunkMod) {
    prompt += L"Choose how to proceed:\n"
              L"  \u2022 [YES] = 1-Pass Upgrade to Latest Local SPS + Apply Gunk Mod in RAM\n"
              L"  \u2022 [NO]  = Update to Latest Stock SPS Firmware Only\n"
              L"  \u2022 [CANCEL] = Abort Flash";
    if (modalGuard) modalGuard(true);
    const int ans = MessageBoxW(hwnd, prompt.c_str(),
                                L"Outdated Factory Firmware Detected \u2014 Latest OEM SPS Gate",
                                MB_ICONWARNING | MB_YESNOCANCEL | MB_DEFBUTTON1);
    if (modalGuard) modalGuard(false);
    if (ans == IDYES) return SpsGateDecision::UPGRADE_LATEST_WITH_GUNKMOD;
    if (ans == IDNO)  return SpsGateDecision::UPGRADE_LATEST_STOCK_ONLY;
    return SpsGateDecision::CANCELLED;
  } else {
    prompt += L"Gunk binary mods are fail-closed to exact verified stock revisions.\n"
              L"Would you like to update this module to Latest Stock OEM SPS Firmware first?\n\n"
              L"  \u2022 [YES] = Update to Latest Stock SPS Only\n"
              L"  \u2022 [NO]  = Abort Flash";
    if (modalGuard) modalGuard(true);
    const int ans = MessageBoxW(hwnd, prompt.c_str(),
                                L"Outdated Factory Firmware Detected \u2014 Latest OEM SPS Gate",
                                MB_ICONWARNING | MB_YESNO | MB_DEFBUTTON1);
    if (modalGuard) modalGuard(false);
    if (ans == IDYES) return SpsGateDecision::UPGRADE_LATEST_STOCK_ONLY;
    return SpsGateDecision::CANCELLED;
  }
}

} // namespace globaltis_import
} // namespace gd_studio
