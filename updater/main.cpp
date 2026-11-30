#if defined(_WIN32) && !defined(NOMINMAX)
#define NOMINMAX
#endif

// SPDX-License-Identifier: GPL-2.0-or-later
// Offline transactions and a separate, non-mutating OBS process wait.
#include <array>
#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>
#include <memory>
#include <vector>
#include <set>
#ifdef ORS_HAVE_LIBARCHIVE
#include <archive.h>
#include <archive_entry.h>
#endif
#ifdef _WIN32
#include <windows.h>
#include <bcrypt.h>
#if defined(ORS_HAVE_LIBARCHIVE)
#include <tlhelp32.h>
#endif
#else
#include <openssl/evp.h>
#include <memory>
#endif
#include "process_wait.hpp"
#if defined(__linux__) && defined(ORS_HAVE_LIBARCHIVE)
#include <spawn.h>
#include <fcntl.h>
#endif
namespace fs = std::filesystem;
namespace {
constexpr std::uintmax_t maxBytes = 64u * 1024u * 1024u;
#ifdef _WIN32
constexpr auto binaryName = L"obs-remote-studio.dll";
#else
constexpr auto binaryName = "obs-remote-studio.so";
#endif
using Digest = std::array<unsigned char, 32>;
void require(bool condition, const char *message) {
    if (!condition) throw std::runtime_error(message);
}
class Sha256 {
#ifdef _WIN32
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    void close() noexcept {
        if (hash) BCryptDestroyHash(hash);
        if (algorithm) BCryptCloseAlgorithmProvider(algorithm, 0);
    }
    static void check(NTSTATUS result) { require(result >= 0, "SHA-256 operation failed"); }
public:
    Sha256() {
        try {
            check(BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0));
            check(BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0));
        } catch (...) { close(); throw; }
    }
    ~Sha256() { close(); }
    void add(const char *p, std::size_t n) {
        check(BCryptHashData(hash, reinterpret_cast<PUCHAR>(const_cast<char *>(p)), static_cast<ULONG>(n), 0));
    }
    Digest finish() { Digest out{}; check(BCryptFinishHash(hash, out.data(), static_cast<ULONG>(out.size()), 0)); return out; }
#else
    std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> context{EVP_MD_CTX_new(), EVP_MD_CTX_free};
public:
    Sha256() { require(context && EVP_DigestInit_ex(context.get(), EVP_sha256(), nullptr)==1, "SHA-256 initialization failed"); }
    void add(const char *p, std::size_t n) { require(EVP_DigestUpdate(context.get(), p, n)==1, "SHA-256 operation failed"); }
    Digest finish() { Digest out{}; unsigned int n=0; require(EVP_DigestFinal_ex(context.get(), out.data(), &n)==1 && n==out.size(), "SHA-256 operation failed"); return out; }
#endif
    Sha256(const Sha256 &) = delete;
    Sha256 &operator=(const Sha256 &) = delete;
};
std::string hex(const Digest &digest) {
    constexpr char alphabet[]="0123456789abcdef";
    std::string result; result.reserve(64);
    for (auto byte:digest) { result += alphabet[byte >> 4]; result += alphabet[byte & 15]; }
    return result;
}
std::string normalize(std::string value) {
    require(value.size()==64, "Expected exactly 64 SHA-256 hexadecimal digits");
    for (char &c:value) {
        if (c>='A' && c<='F') c=static_cast<char>(c-'A'+'a');
        require((c>='0' && c<='9') || (c>='a' && c<='f'), "Invalid SHA-256 digest");
    }
    return value;
}
void stage(const fs::path &source, const std::string &expectedHash, const fs::path &directory) {
    require(source.is_absolute() && directory.is_absolute(), "Use absolute input and staging paths");
    require(source.filename()==binaryName, "Wrong plugin binary name for this platform");
    require(fs::is_regular_file(fs::symlink_status(source)), "Input must be a regular, non-symlink file");
    const auto expectedSize=fs::file_size(source);
    require(expectedSize>0 && expectedSize<=maxBytes, "Input size must be between 1 byte and 64 MiB");
    std::ifstream in(source, std::ios::binary);
    require(bool(in), "Could not open input binary");
    // Exclusive creation: never reuse or clean up a pre-existing directory.
    require(fs::create_directory(directory), "Staging directory must not already exist");
    const auto output=directory/binaryName;
    try {
#ifndef _WIN32
        fs::permissions(directory, fs::perms::owner_all, fs::perm_options::replace);
#endif
        std::ofstream out(output, std::ios::binary | std::ios::trunc);
        require(bool(out), "Could not create staged binary");
        Sha256 hash;
        std::array<char, 65536> buffer{};
        std::uintmax_t total=0;
        while (in.read(buffer.data(), static_cast<std::streamsize>(buffer.size())) || in.gcount()>0) {
            auto n=in.gcount();
            total += static_cast<std::uintmax_t>(n);
            require(total<=maxBytes, "Input exceeded size limit");
            hash.add(buffer.data(), static_cast<std::size_t>(n));
            out.write(buffer.data(), n);
            require(bool(out), "Staging write failed");
        }
        require(in.eof() && !in.bad() && total==expectedSize, "Input changed or could not be read");
        require(hex(hash.finish())==expectedHash, "SHA-256 mismatch; staged binary rejected");
        out.flush(); require(bool(out), "Staging flush failed");
        out.close(); require(bool(out), "Staging close failed");
#ifndef _WIN32
        fs::permissions(output, fs::perms::owner_read | fs::perms::owner_write, fs::perm_options::replace);
#endif
    } catch (...) {
        std::error_code ec; fs::remove(output, ec); fs::remove(directory, ec);
        throw;
    }
}
// Existing path components must be ordinary directories/files, not symlinks or
// Windows reparse points. This is not a sandbox against a hostile local user.
void ordinaryPath(const fs::path &p) {
    require(p.is_absolute() && p == p.lexically_normal(), "Use normalized absolute paths");
    for (auto part = p; !part.empty(); part = part.parent_path()) {
        auto status = fs::symlink_status(part);
        require(fs::exists(status) && !fs::is_symlink(status), "Missing path or symlink component");
#ifdef _WIN32
        const auto attr = GetFileAttributesW(part.c_str());
        require(attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_REPARSE_POINT), "Reparse point refused");
#endif
        if (part == part.root_path()) break;
    }
}
void validateTarget(const fs::path &target) {
    ordinaryPath(target);
    require(target.filename()==binaryName && fs::is_regular_file(target), "Expected existing plugin binary");
    auto parent=target.parent_path();
#ifdef _WIN32
    require(parent.filename()==L"obs-remote-studio", "Unexpected Windows plugin layout");
#else
    require(parent.filename()=="64bit" && parent.parent_path().filename()=="bin" &&
            parent.parent_path().parent_path().filename()=="obs-remote-studio", "Unexpected Linux plugin layout");
#endif
}
void validateBackup(const fs::path &target, const fs::path &backup) {
    require(backup.is_absolute() && backup==backup.lexically_normal() &&
            backup.parent_path()==target.parent_path(), "Backup must be a sibling directory of the plugin binary");
    const auto name=backup.filename().string();
    const std::string prefix=".obs-remote-studio-backup-";
    require(name.size()>prefix.size() && name.compare(0,prefix.size(),prefix)==0 &&
            name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_",prefix.size())==std::string::npos,
            "Invalid backup directory name");
}

std::string fileHash(const fs::path &p) {
    ordinaryPath(p);
    require(fs::is_regular_file(p), "Expected a regular file");
    const auto size=fs::file_size(p);
    require(size>0 && size<=maxBytes, "File size outside permitted range");
    std::ifstream in(p,std::ios::binary); require(bool(in), "Cannot read file");
    Sha256 h; std::array<char,65536> buffer{}; std::uintmax_t total=0;
    while(in.read(buffer.data(),static_cast<std::streamsize>(buffer.size())) || in.gcount()>0) {
        auto n=in.gcount(); total+=static_cast<std::uintmax_t>(n);
        require(total<=maxBytes,"File exceeded size limit"); h.add(buffer.data(),static_cast<std::size_t>(n));
    }
    require(in.eof() && !in.bad() && total==size,"File changed or read failed");
    return hex(h.finish());
}
// Only recognize our exact, verified transaction format. Never recursively
// delete a directory: unexpected files, symlinks, and reparse points survive.
struct BackupRecord { std::string oldHash, newHash; };
BackupRecord readBackup(const fs::path &target,const fs::path &backup) {
    validateBackup(target,backup); ordinaryPath(backup);
    require(fs::is_directory(backup),"Expected backup directory");
    const auto manifestPath=backup/"transaction.txt";
    ordinaryPath(manifestPath);
    require(fs::is_regular_file(manifestPath) && fs::file_size(manifestPath)==std::string("ORS-ROLLBACK-1\n").size()+130,"Invalid backup manifest");
    std::ifstream manifest(manifestPath,std::ios::binary);
    std::string version,oldHash,newHash,extra;
    require(bool(std::getline(manifest,version)) && bool(std::getline(manifest,oldHash)) &&
            bool(std::getline(manifest,newHash)) && !std::getline(manifest,extra) && version=="ORS-ROLLBACK-1", "Invalid backup manifest");
    oldHash=normalize(oldHash); newHash=normalize(newHash);
    require(oldHash!=newHash,"Invalid backup version pair");
    require(fileHash(backup/"previous.bin")==oldHash,"Backup SHA-256 mismatch");
    return {oldHash,newHash};
}
fs::path latestBackup(const fs::path &target,const std::string &current) {
    fs::path best;
    fs::file_time_type newest{};
    for(const auto &entry:fs::directory_iterator(target.parent_path())) {
        try {
            const auto path=entry.path();
            if(readBackup(target,path).newHash!=current)continue;
            const auto stamp=fs::last_write_time(path/"transaction.txt");
            if(best.empty() || stamp>newest || (stamp==newest && path>best)) {best=path;newest=stamp;}
        } catch(const std::exception &) { /* Unrecognized or invalid backup is not eligible. */ }
    }
    require(!best.empty(),"No verified previous-version backup matches the installed plugin");
    return best;
}
void pruneBackups(const fs::path &target,const fs::path &keep) noexcept {
    // Run only after successful replacement, while holding the transaction lock.
    // A cleanup error must never turn a completed transaction into a failure.
    try {
        std::vector<fs::path> paths;
        for(const auto &entry:fs::directory_iterator(target.parent_path())) paths.push_back(entry.path());
        for(const auto &path:paths) {
            if(path==keep)continue;
            try {
                validateBackup(target,path);
            } catch(const std::exception &) {continue;}
            try {
                (void)readBackup(target,path);
                unsigned members=0;
                for(const auto &member:fs::directory_iterator(path)) {
                    const auto name=member.path().filename();
                    require(name=="previous.bin" || name=="transaction.txt","Unexpected backup contents");
                    ordinaryPath(member.path());
                    require(fs::is_regular_file(member.path()),"Unexpected backup member type");
                    ++members;
                }
                require(members==2,"Incomplete backup directory");
                // No recursive removal, and no removal of a directory containing anything else.
                require(fs::remove(path/"previous.bin"),"Cannot remove obsolete backup binary");
                require(fs::remove(path/"transaction.txt"),"Cannot remove obsolete backup manifest");
                require(fs::remove(path),"Cannot remove obsolete backup directory");
            } catch(const std::exception &) {
                std::cout << "CLEANUP=WARNING: an obsolete or unrecognized backup was preserved or could not be fully removed; inspect the plugin directory.\n";
            }
        }
    } catch(...) {
        // Avoid exceptions escaping after commit, even if directory enumeration fails.
        try { std::cout << "CLEANUP=WARNING: backup cleanup incomplete.\n"; } catch(...) {}
    }
}
#include "archive_extract.hpp"
// Lock is exclusive across install/rollback invocations for the same binary.
// After an interrupted process a leftover lock deliberately blocks further updates.
class TransactionLock {
    fs::path path;
public:
    explicit TransactionLock(const fs::path &parent):path(parent/".obs-remote-studio-update-lock") {
        require(fs::create_directory(path),"Update lock exists; inspect interrupted transaction before recovery");
        try {
#ifndef _WIN32
            fs::permissions(path,fs::perms::owner_all,fs::perm_options::replace);
#endif
        } catch (...) { std::error_code ec; fs::remove(path,ec); throw; }
    }
    ~TransactionLock() { std::error_code ec; fs::remove(path/"candidate"/binaryName,ec); fs::remove(path/"candidate",ec); fs::remove(path/"restore"/binaryName,ec); fs::remove(path/"restore",ec); fs::remove(path,ec); }
    const fs::path &directory() const {return path;}
    TransactionLock(const TransactionLock&)=delete;
    TransactionLock &operator=(const TransactionLock&)=delete;
};
void replaceBinary(const fs::path &candidate,const fs::path &target) {
#ifndef _WIN32
    const auto mode=fs::status(target).permissions() & (fs::perms::owner_all | fs::perms::group_all | fs::perms::others_all);
    fs::permissions(candidate,mode,fs::perm_options::replace);
    fs::rename(candidate,target); // Same filesystem: atomic replacement.
#else
    require(MoveFileExW(candidate.c_str(),target.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)!=0,
            "Windows replacement failed; close OBS and check write permission");
#endif
}
void installOffline(const fs::path &source,const std::string &digest,const fs::path &target,const fs::path &backup,const std::string &expectedPrevious={},const std::function<void()> &guard={},bool retainBackup=true) {
    validateTarget(target); validateBackup(target,backup); ordinaryPath(source);
    require(!fs::equivalent(source,target),"Candidate and installed binary must differ");
    TransactionLock lock(target.parent_path());
    const auto previous=fileHash(target);
    require(expectedPrevious.empty()||previous==expectedPrevious,"Installed binary changed before transaction");
    require(previous!=digest,"Candidate is identical to installed binary");
    const auto candidateDir=lock.directory()/"candidate";
    stage(source,digest,candidateDir);
    // Store original before replacement. stage() exclusively creates the backup directory.
    stage(target,previous,backup);
    // Backup uses a non-plugin extension so OBS cannot load it as another plugin.
    fs::rename(backup/binaryName,backup/"previous.bin");
    std::ofstream manifest(backup/"transaction.txt",std::ios::binary|std::ios::trunc);
    require(bool(manifest),"Cannot write backup manifest");
    manifest << "ORS-ROLLBACK-1\n" << previous << '\n' << digest << '\n';
    manifest.flush(); require(bool(manifest),"Cannot flush backup manifest");
    manifest.close(); require(bool(manifest),"Cannot close backup manifest");
    require(fileHash(backup/"previous.bin")==previous,"Backup verification failed");
    require(fileHash(target)==previous,"Installed binary changed during update");
    require(fileHash(candidateDir/binaryName)==digest,"Candidate changed during update");
    // Nothing after the replacement may fail the transaction. On earlier errors the
    // original target is untouched and any already-created backup is retained.
    if(guard)guard();
    replaceBinary(candidateDir/binaryName,target);
    pruneBackups(target,retainBackup?backup:fs::path{});
}
void rollbackOffline(const fs::path &target,const fs::path &requested,const std::function<void()> &guard={}) {
    validateTarget(target);
    TransactionLock lock(target.parent_path());
    const auto current=fileHash(target);
    const auto backup=requested=="--latest"?latestBackup(target,current):requested;
    const auto record=readBackup(target,backup);
    const auto &oldHash=record.oldHash;
    const auto &newHash=record.newHash;
    require(current==newHash,"Installed binary does not match this backup's replacement");
    const auto old=backup/"previous.bin";
    // Copy into a private staging directory with the platform filename. Never
    // consume or rename the retained backup when restoring it.
    const auto restore=lock.directory()/"restore";
    require(fs::create_directory(restore),"Cannot create rollback staging directory");
    const auto candidate=restore/binaryName;
    require(fs::copy_file(old,candidate),"Cannot stage backup");
    require(fileHash(candidate)==oldHash && fileHash(target)==newHash,"Rollback verification failed");
    if(guard)guard();
    replaceBinary(candidate,target);
    pruneBackups(target,backup);
}

#if (defined(__linux__) || defined(_WIN32)) && defined(ORS_HAVE_LIBARCHIVE)
// Best-effort second-instance check. Do not reopen OBS until the job finishes.
void requireNoOtherObs() {
#ifdef _WIN32
    // Snapshot process names across sessions; conservatively refuse any OBS.
    const HANDLE snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0);
    require(snapshot!=INVALID_HANDLE_VALUE,"Cannot enumerate Windows processes");
    const std::unique_ptr<void,decltype(&CloseHandle)> owner(snapshot,CloseHandle);
    PROCESSENTRY32W entry{};
    entry.dwSize=sizeof(entry);
    require(Process32FirstW(snapshot,&entry)!=0,"Cannot enumerate Windows processes");
    do {
        require(CompareStringOrdinal(entry.szExeFile,-1,L"obs64.exe",-1,TRUE)!=CSTR_EQUAL &&
                CompareStringOrdinal(entry.szExeFile,-1,L"obs32.exe",-1,TRUE)!=CSTR_EQUAL,
                "Another OBS instance is running; close all OBS windows before updating");
    } while(Process32NextW(snapshot,&entry));
    require(GetLastError()==ERROR_NO_MORE_FILES,"Cannot finish enumerating Windows processes");
#else
    for (const auto &entry : fs::directory_iterator("/proc")) {
        const auto name=entry.path().filename().string();
        if(name.empty() || name.find_first_not_of("0123456789")!=std::string::npos) continue;
        std::error_code ec;
        const auto image=fs::read_symlink(entry.path()/"exe",ec);
        if(!ec) {
            const auto base=image.filename().string();
            require(base!="obs" && base!="obs-studio" && base!="obs (deleted)" && base!="obs-studio (deleted)","Another OBS instance is running; close all OBS windows before updating");
        }
    }
#endif
}
// Stage and replace a matched plugin/helper pair. The existing per-plugin lock
// covers both files. This is recoverable, not an atomic two-file filesystem commit.
fs::path installedHelper(const fs::path &target) {
    validateTarget(target);
#ifdef _WIN32
    const auto helper=target.parent_path()/"updater"/L"obs-remote-studio-updater.exe";
#else
    const auto helper=target.parent_path().parent_path().parent_path()/"updater"/"obs-remote-studio-updater";
#endif
    ordinaryPath(helper);
    require(fs::is_regular_file(helper),"Expected existing updater helper");
    require(!fs::equivalent(helper,target),"Plugin and helper must be different files");
    return helper;
}
// Returns false for an identical pair. For a live handoff, verify both files and
// prepare recovery under the lock before asking OBS to close.
bool installReleaseOffline(const fs::path &zip,const std::string &digest,const fs::path &target,
                           const std::function<void()> &handoff={},const std::string &expectedHelper={}) {
    const auto helper=installedHelper(target);
    if(!handoff)requireNoOtherObs();
    TransactionLock lock(target.parent_path());
    const auto dir=lock.directory();
    const auto release=dir/"release";
    const auto oldPlugin=dir/"previous-plugin.bin", oldHelper=dir/"previous-helper.bin";
    const auto journal=dir/"pair-transaction.txt";
    const auto newPlugin=release/binaryName, newHelper=release/helper.filename();
    auto clean=[&]() noexcept {
        std::error_code ec;
        bool failed=false;
        for(const auto &p:{newPlugin,newHelper,release,oldPlugin,oldHelper,journal}) {
            // Preserve a journal if other cleanup failed; no recursive removal.
            if(p==journal && failed)break;
            fs::remove(p,ec); if(ec)failed=true;
        }
        if(failed)try {std::cout << "CLEANUP=WARNING: paired transaction files retained; inspect update lock.\n";}catch(...){}
    };
    std::string previousPlugin,previousHelper,nextPlugin,nextHelper;
    bool replacing=false;
    try {
        previousPlugin=fileHash(target);previousHelper=fileHash(helper);
        require(expectedHelper.empty()||expectedHelper==previousHelper,"Installed helper changed before transaction");
        extractPackage(zip,digest,release,true);
        nextPlugin=fileHash(newPlugin);nextHelper=fileHash(newHelper);
        if(previousPlugin==nextPlugin && previousHelper==nextHelper) {
            require(fileHash(target)==previousPlugin && fileHash(helper)==previousHelper,"Installed pair changed while checking release");
            clean();return false;
        }
        require(fs::copy_file(target,oldPlugin) && fs::copy_file(helper,oldHelper),"Cannot prepare paired recovery copies");
        require(fileHash(oldPlugin)==previousPlugin && fileHash(oldHelper)==previousHelper,"Paired recovery verification failed");
        std::ofstream record(journal,std::ios::binary|std::ios::trunc);
        require(bool(record),"Cannot write paired recovery manifest");
        record << "ORS-PAIR-1\n" << previousPlugin << '\n' << previousHelper << '\n' << nextPlugin << '\n' << nextHelper << '\n';
        record.close();require(bool(record),"Cannot close paired recovery manifest");
        if(handoff)handoff();
        requireNoOtherObs();
        require(fileHash(target)==previousPlugin && fileHash(helper)==previousHelper &&
                fileHash(newPlugin)==nextPlugin && fileHash(newHelper)==nextHelper,"Paired files changed before replacement");
        replacing=true;
        // Helper first: a Windows executable still in use fails before changing the plugin.
        if(previousHelper!=nextHelper)replaceBinary(newHelper,helper);
        requireNoOtherObs();
        if(previousPlugin!=nextPlugin)replaceBinary(newPlugin,target);
        require(fileHash(target)==nextPlugin && fileHash(helper)==nextHelper,"Installed pair verification failed");
    } catch(...) {
        if(replacing) {
            try {
                // Restore only files that still match our known replacement. Never overwrite
                // an unexpected third version. Preserve both originals if recovery fails.
                auto restore=[&](const fs::path &installed,const fs::path &saved,const std::string &before,const std::string &after) {
                    const auto current=fileHash(installed);
                    if(current==before)return;
                    require(current==after && fileHash(saved)==before,"Unexpected binary during paired recovery");
                    requireNoOtherObs();
                    // Keep the recovery copy until both originals have been verified.
                    const auto staged=release/(saved.filename().string()+".restore");
                    require(fs::copy_file(saved,staged),"Cannot stage paired recovery");
                    require(fileHash(staged)==before,"Paired recovery staging verification failed");
                    replaceBinary(staged,installed);
                };
                restore(target,oldPlugin,previousPlugin,nextPlugin);
                restore(helper,oldHelper,previousHelper,nextHelper);
                require(fileHash(target)==previousPlugin && fileHash(helper)==previousHelper,"Paired recovery verification failed");
            } catch(...) {
                throw std::runtime_error("Paired replacement failed and recovery is incomplete; do not start OBS. Recovery files retained in the update lock directory");
            }
        }
        clean();throw;
    }
    clean();
    pruneBackups(target,{});
    return true;
}
void reportReleaseResult(bool changed) {
    std::cout << (changed?"RESULT=SUCCESS\nPlugin and updater installed; temporary recovery cleanup attempted.\n":
                           "RESULT=SUCCESS\nSelected release already installed; no replacement needed.\n") << std::flush;
}
#ifdef _WIN32
// The calling OBS UI supplies its original cwd and explicitly opts in only
// after checking its own command line. The executable comes from the same
// process handle used for waiting; never use a caller-provided executable.
struct ObsRestart {
    fs::path executable, cwd;
    ObsRestart(std::uint32_t, const ors_process::ObsProcess &process, bool enabled,const fs::path &originalCwd={}) {
        if(!enabled)return;
        require(!originalCwd.empty(),"Windows automatic restart requires original OBS working directory");
        executable=process.executablePath(); cwd=originalCwd;
        ordinaryPath(executable); ordinaryPath(cwd);
        require(fs::is_regular_file(executable) && fs::is_directory(cwd),"Cannot capture OBS restart location");
        require(!process.wait(0),"OBS exited before restart location was captured");
    }
    void launch() const {
        if(executable.empty())return;
        try {
            requireNoOtherObs();
            ordinaryPath(executable); ordinaryPath(cwd);
            require(fs::is_regular_file(executable) && fs::is_directory(cwd),"OBS restart location no longer available");
            // Explicit image and quoted argv[0]; no shell, switches or inherited handles.
            std::wstring command=L"\""+executable.wstring()+L"\"";
            STARTUPINFOW startup{}; startup.cb=sizeof(startup);
            PROCESS_INFORMATION child{};
            require(CreateProcessW(executable.c_str(),command.data(),nullptr,nullptr,FALSE,0,nullptr,cwd.c_str(),&startup,&child)!=0,
                    "Could not launch OBS executable");
            CloseHandle(child.hThread); CloseHandle(child.hProcess);
            std::cout << "RESTART=LAUNCHED\n" << std::flush;
        } catch(const std::exception &e) {
            std::cout << "RESTART=FAILED: " << e.what() << "; start OBS manually.\n" << std::flush;
        }
    }
};
#else
// Only restart the executable of the captured OBS process, with no command-line
// switches. Refuse custom launch arguments rather than losing portable/profile
// selection or replaying a start-streaming flag. Keep the original cwd and env.
struct ObsRestart {
    fs::path executable, cwd;
    ObsRestart(std::uint32_t pid, const ors_process::ObsProcess &process, bool enabled,const fs::path & /*unused*/ = {}) {
        if(!enabled)return;
        const auto proc=fs::path("/proc")/std::to_string(pid);
        executable=fs::read_symlink(proc/"exe"); cwd=fs::read_symlink(proc/"cwd");
        require(executable.is_absolute() && fs::is_regular_file(executable) && cwd.is_absolute() && fs::is_directory(cwd),"Cannot capture OBS restart location");
        require(executable.filename()=="obs" || executable.filename()=="obs-studio","Invalid OBS restart executable");
        std::ifstream cmd(proc/"cmdline",std::ios::binary);
        std::string first;
        require(bool(std::getline(cmd,first,'\0')) && !first.empty() && cmd.peek()==std::char_traits<char>::eof(),"Automatic restart requires OBS launched without custom arguments; use manual shutdown/restart");
        require(!process.wait(0),"OBS exited before restart location was captured");
    }
    void launch() const {
        if(executable.empty())return;
        // Transaction has already succeeded. A restart failure is not an install failure.
        try {
            requireNoOtherObs();
            require(::chdir(cwd.c_str())==0,"Cannot restore original OBS working directory");
            posix_spawn_file_actions_t actions;
            require(posix_spawn_file_actions_init(&actions)==0,"Cannot initialize OBS restart");
            int error=posix_spawn_file_actions_addopen(&actions,0,"/dev/null",O_RDONLY,0);
            if(!error)error=posix_spawn_file_actions_addopen(&actions,1,"/dev/null",O_WRONLY,0);
            if(!error)error=posix_spawn_file_actions_addopen(&actions,2,"/dev/null",O_WRONLY,0);
            auto image=executable.string(); char *args[]={image.data(),nullptr}; pid_t child=0;
            if(!error)error=posix_spawn(&child,image.c_str(),&actions,nullptr,args,environ);
            posix_spawn_file_actions_destroy(&actions);
            require(error==0,"Could not launch OBS executable");
            std::cout << "RESTART=LAUNCHED\n" << std::flush;
        } catch(const std::exception &e) {
            std::cout << "RESTART=FAILED: " << e.what() << "; start OBS manually.\n" << std::flush;
        }
    }
};
#endif
// Only execute the paired handoff from a separate verified copy of the current
// helper. The installed helper can then be replaced even on Windows.
fs::path runningHelperPath() {
#ifdef _WIN32
    std::wstring path(32768,L'\0');
    const DWORD n=GetModuleFileNameW(nullptr,path.data(),static_cast<DWORD>(path.size()));
    require(n>0 && n<path.size(),"Cannot identify running updater executable");
    path.resize(n);return fs::path(path).lexically_normal();
#else
    return fs::read_symlink("/proc/self/exe").lexically_normal();
#endif
}
// A later OBS session may remove only a completed, dedicated job. On Windows
// a still-running helper or open log will cause removal to fail; retry later.
void cleanupFinishedJob(const fs::path &root,const fs::path &job,const std::string &digest) {
    ordinaryPath(root);ordinaryPath(job);
    require(fs::is_directory(root) && fs::is_directory(job) && fs::equivalent(job.parent_path(),root),
            "Update job is not directly inside the temporary root");
    const auto name=job.filename().string();
    const std::string prefix="ors-update-";
    require(name.size()>prefix.size() && name.compare(0,prefix.size(),prefix)==0 &&
            name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_",prefix.size())==std::string::npos,
            "Invalid update job name");
#ifdef _WIN32
    const auto runner=job/"obs-remote-studio-updater.exe";
#else
    const auto runner=job/"obs-remote-studio-updater";
#endif
    const auto log=job/"result.log";
    ordinaryPath(log);
    require(fs::is_regular_file(log) && fs::file_size(log)<=16384,"Invalid update result log");
    std::ifstream in(log,std::ios::binary);
    std::array<char,16385> buffer{};
    require(bool(in),"Cannot open update result log");
    in.read(buffer.data(),static_cast<std::streamsize>(buffer.size()));
    require(in.eof() && !in.bad() && in.gcount()<=16384,"Cannot read update result log");
    const std::string raw(buffer.data(),static_cast<std::size_t>(in.gcount()));
    in.close();
    Sha256 h;h.add(raw.data(),raw.size());
    require(hex(h.finish())==digest,"Update result changed before cleanup");
    std::string text;for(char c:raw)if(c!='\r')text+=c;
    const std::string end="JOB=FINISHED\n";
    require(text.find("\nRESULT=SUCCESS\n")!=std::string::npos || text.compare(0,15,"RESULT=SUCCESS\n")==0,
            "Update did not report success");
    require(text.size()>=end.size() && text.compare(text.size()-end.size(),end.size(),end)==0 &&
            text.find("CLEANUP=WARNING")==std::string::npos && text.find("Updater refused:")==std::string::npos,
            "Update job not safely finished");
    for(const auto &entry:fs::directory_iterator(job)) {
        const auto path=entry.path();
        require(path==runner || path==log,"Unexpected file in update job; preserving directory");
        ordinaryPath(path);
        require(fs::is_regular_file(path),"Unexpected update job file type");
    }
    if(fs::exists(fs::symlink_status(runner))) {
        require(!fs::equivalent(runningHelperPath(),runner),"Cannot clean the running helper");
        require(fs::remove(runner),"Cannot remove temporary helper");
    }
    require(fileHash(log)==digest && fs::remove(log),"Cannot remove archived update log");
    require(fs::remove(job),"Cannot remove completed update job directory");
    std::cout << "CLEANUP=SUCCESS\n";
}
void installReleaseAfterObs(const std::string &pid,const std::string &timeout,const fs::path &zip,
                            const std::string &digest,const fs::path &target,bool restart=false,const fs::path &restartCwd={}) {
    const auto helper=installedHelper(target);
    ordinaryPath(zip);
    const auto job=zip.parent_path();
    require(zip.filename()=="package.zip" && job.filename().string().compare(0,11,"ors-update-")==0,
            "Expected dedicated paired update job directory");
    const auto runner=job/helper.filename();
    ordinaryPath(runner);
    require(fs::equivalent(runningHelperPath(),runner) && !fs::equivalent(runner,helper),
            "Run paired update from a separate temporary helper copy");
    const auto runnerHash=fileHash(runner);
    require(runnerHash==fileHash(helper),"Temporary helper does not match installed helper");
    auto id=ors_process::number(pid,static_cast<std::uint32_t>(std::numeric_limits<int>::max()));
    auto ms=ors_process::number(timeout,300000);
    ors_process::ObsProcess process(id);
    ObsRestart relaunch(id,process,restart,restartCwd);
    const bool changed=installReleaseOffline(zip,digest,target,[&]{
        std::cout << "READY\n" << std::flush;
        require(process.wait(ms),"Timed out waiting for OBS; no installation performed");
    },runnerHash);
    // The verified ZIP belongs to this job. Never delete unrelated files or a
    // changed download. Keep the log and running copy for later safe cleanup.
    try {
        require(fileHash(zip)==digest && fs::remove(zip),"Cannot remove verified package");
    } catch(...) {
        std::cout << "CLEANUP=WARNING: disposable update package retained.\n" << std::flush;
    }
    reportReleaseResult(changed);
    if(changed)relaunch.launch();
    std::cout << "JOB=FINISHED\n" << std::flush;
}
void installAfterObs(const std::string &pid,const std::string &timeout,const fs::path &zip,const std::string &digest,const fs::path &target,const fs::path &backup,const fs::path &stageDir,bool restart=false,const fs::path &restartCwd={},bool versionManager=false) {
    validateTarget(target); validateBackup(target,backup);
    require(!fs::exists(backup),"Backup already exists");
    const auto previous=fileHash(target);
    auto id=ors_process::number(pid,static_cast<std::uint32_t>(std::numeric_limits<int>::max()));
    auto ms=ors_process::number(timeout,300000);
    ors_process::ObsProcess process(id);
    ObsRestart relaunch(id,process,restart,restartCwd);
    // Only the new version-manager command owns these disposable files.
    // Never delete arbitrary input paths accepted by the legacy commands.
    if(versionManager) {
        ordinaryPath(zip);ordinaryPath(stageDir.parent_path());
        require(zip.filename()=="package.zip" && stageDir.filename()=="candidate" &&
                zip.parent_path()==stageDir.parent_path() &&
                zip.parent_path().filename().string().compare(0,11,"ors-update-")==0,
                "Expected dedicated version-manager job directory");
    }
    extractPackage(zip,digest,stageDir);
    // From here the extractor has exclusively created the staging directory.
    // Cleanup only named ordinary files. Retain the job log and any unknown files.
    auto cleanup=[&]() noexcept {
        if(!versionManager)return;
        try {
            ordinaryPath(stageDir/binaryName);ordinaryPath(zip);
            require(fs::is_regular_file(stageDir/binaryName)&&fs::is_regular_file(zip),"Unexpected job file type");
            require(fs::remove(stageDir/binaryName),"Cannot remove staged candidate");
            require(fs::remove(stageDir),"Cannot remove candidate directory");
            require(fs::remove(zip),"Cannot remove downloaded package");
        } catch(...) {
            try {std::cout << "CLEANUP=WARNING: disposable update files could not be fully removed.\n";}catch(...){}
        }
    };
    const auto candidate=stageDir/binaryName;
    const auto candidateHash=fileHash(candidate);
    if(versionManager&&candidateHash==previous) {
        require(fileHash(target)==previous,"Installed binary changed while checking selected version");
        cleanup();
        std::cout << "RESULT=SUCCESS\nSelected version already installed (identical binary); no restart needed.\n" << std::flush;
        return;
    }
    require(candidateHash!=previous,"Candidate is identical to installed binary");
    std::cout << "READY\n" << std::flush;
    require(process.wait(ms),"Timed out waiting for OBS; no installation performed");
    requireNoOtherObs();
    require(fileHash(target)==previous,"Installed binary changed while waiting for OBS");
    installOffline(candidate,candidateHash,target,backup,previous,requireNoOtherObs,!versionManager);
    cleanup();
    std::cout << (versionManager?"RESULT=SUCCESS\nVersion installation complete; verified backup cleanup attempted.\n":"RESULT=SUCCESS\nInstallation complete; verified backup retained.\n") << std::flush;
    relaunch.launch();
}
void rollbackAfterObs(const std::string &pid,const std::string &timeout,const fs::path &target,const fs::path &requested,bool restart=false,const fs::path &restartCwd={}) {
    validateTarget(target);
    const auto previous=fileHash(target);
    const auto backup=requested=="--latest"?latestBackup(target,previous):requested;
    require(readBackup(target,backup).newHash==previous,"Installed binary does not match this backup's replacement");
    auto id=ors_process::number(pid,static_cast<std::uint32_t>(std::numeric_limits<int>::max()));
    auto ms=ors_process::number(timeout,300000);
    ors_process::ObsProcess process(id);
    ObsRestart relaunch(id,process,restart,restartCwd);
    std::cout << "READY\n" << std::flush;
    require(process.wait(ms),"Timed out waiting for OBS; no rollback performed");
    std::cout << "OBS_EXITED\n" << std::flush;
    requireNoOtherObs();
    require(fileHash(target)==previous,"Installed binary changed while waiting for OBS");
    rollbackOffline(target,backup,requireNoOtherObs);
    std::cout << "RESULT=SUCCESS\nRollback complete; backup retained.\n" << std::flush;
    relaunch.launch();
}
#endif

}
#ifdef _WIN32
int wmain(int argc, wchar_t **argv) {
#else
int main(int argc, char **argv) {
#endif
    try {
        if (argc==2 && fs::path(argv[1])=="--version") {
            std::cout << "OBS Remote Studio updater protocol 2 (offline transactions and staging)\n"; return 0;
        }
        if (argc==2 && fs::path(argv[1])=="--retention-support") {
            std::cout << "Single verified previous-version backup available\n"; return 0;
        }
        if (argc==2 && fs::path(argv[1])=="--version-manager-support") {
#if (defined(__linux__) || defined(_WIN32)) && defined(ORS_HAVE_LIBARCHIVE)
            std::cout << "GitHub version installation without retained backups available\n"; return 0;
#else
            return 1;
#endif
        }
        if (argc==2 && fs::path(argv[1])=="--handoff-support") {
#if defined(_WIN32) && defined(ORS_HAVE_LIBARCHIVE)
            std::cout << "Windows verified package handoff available\n"; return 0;
#elif defined(__linux__) && defined(ORS_HAVE_LIBARCHIVE)
            std::cout << "Linux verified package handoff available\n"; return 0;
#else
            return 1;
#endif
        }
#if (defined(__linux__) || defined(_WIN32)) && defined(ORS_HAVE_LIBARCHIVE)
        if (argc==2 && fs::path(argv[1])=="--restart-support") {
#ifdef _WIN32
            std::cout << "Windows optional OBS restart available (requires original working directory)\n"; return 0;
#else
            std::cout << "Linux optional OBS restart available\n"; return 0;
#endif
        }
#endif
#if (defined(__linux__) || defined(_WIN32)) && defined(ORS_HAVE_LIBARCHIVE)
#ifdef _WIN32
        if ((argc==9 || ((argc==10 || argc==11) && fs::path(argv[9])=="--restart")) && (fs::path(argv[1])=="--install-after-obs" || fs::path(argv[1])=="--install-version-after-obs")) {
            installAfterObs(fs::path(argv[2]).string(),fs::path(argv[3]).string(),fs::path(argv[4]),normalize(fs::path(argv[5]).string()),fs::path(argv[6]),fs::path(argv[7]),fs::path(argv[8]),argc!=9,argc==11?fs::path(argv[10]):fs::path(),fs::path(argv[1])=="--install-version-after-obs"); return 0;
        }
        if ((argc==6 || ((argc==7 || argc==8) && fs::path(argv[6])=="--restart")) && fs::path(argv[1])=="--rollback-after-obs") {
            rollbackAfterObs(fs::path(argv[2]).string(),fs::path(argv[3]).string(),fs::path(argv[4]),fs::path(argv[5]),argc!=6,argc==8?fs::path(argv[7]):fs::path()); return 0;
        }
#else
        if ((argc==9 || (argc==10 && fs::path(argv[9])=="--restart")) && (fs::path(argv[1])=="--install-after-obs" || fs::path(argv[1])=="--install-version-after-obs")) {
            installAfterObs(fs::path(argv[2]).string(),fs::path(argv[3]).string(),fs::path(argv[4]),normalize(fs::path(argv[5]).string()),fs::path(argv[6]),fs::path(argv[7]),fs::path(argv[8]),argc==10,{},fs::path(argv[1])=="--install-version-after-obs"); return 0;
        }
        if ((argc==6 || (argc==7 && fs::path(argv[6])=="--restart")) && fs::path(argv[1])=="--rollback-after-obs") {
            rollbackAfterObs(fs::path(argv[2]).string(),fs::path(argv[3]).string(),fs::path(argv[4]),fs::path(argv[5]),argc==7); return 0;
        }
#endif
#endif
#if (defined(__linux__) || defined(_WIN32)) && defined(ORS_HAVE_LIBARCHIVE)
        if (argc==5 && fs::path(argv[1])=="--cleanup-finished-job") {
            cleanupFinishedJob(fs::path(argv[2]),fs::path(argv[3]),normalize(fs::path(argv[4]).string()));return 0;
        }
        if (argc==2 && fs::path(argv[1])=="--paired-release-support") {
            std::cout << "Paired release installation from temporary helper available\n"; return 0;
        }
#ifdef _WIN32
        if ((argc==7 || (argc==9 && fs::path(argv[7])=="--restart")) && fs::path(argv[1])=="--install-release-after-obs") {
            installReleaseAfterObs(fs::path(argv[2]).string(),fs::path(argv[3]).string(),fs::path(argv[4]),normalize(fs::path(argv[5]).string()),fs::path(argv[6]),argc==9,argc==9?fs::path(argv[8]):fs::path());return 0;
        }
#else
        if ((argc==7 || (argc==8 && fs::path(argv[7])=="--restart")) && fs::path(argv[1])=="--install-release-after-obs") {
            installReleaseAfterObs(fs::path(argv[2]).string(),fs::path(argv[3]).string(),fs::path(argv[4]),normalize(fs::path(argv[5]).string()),fs::path(argv[6]),argc==8);return 0;
        }
#endif
        if (argc==6 && fs::path(argv[1])=="--install-release-offline" && fs::path(argv[5])=="--obs-closed") {
            reportReleaseResult(installReleaseOffline(fs::path(argv[2]),normalize(fs::path(argv[3]).string()),fs::path(argv[4]))); return 0;
        }
#endif
        if (argc==2 && fs::path(argv[1])=="--archive-support") {
#ifdef ORS_HAVE_LIBARCHIVE
            std::cout << "ZIP extraction available\n"; return 0;
#else
            std::cerr << "ZIP extraction unavailable: helper built without libarchive\n"; return 1;
#endif
        }
        if (argc==5 && (fs::path(argv[1])=="--extract-package" || fs::path(argv[1])=="--extract-release-package")) {
#ifdef ORS_HAVE_LIBARCHIVE
            extractPackage(fs::path(argv[2]),normalize(fs::path(argv[3]).string()),fs::path(argv[4]),fs::path(argv[1])=="--extract-release-package"); return 0;
#else
            throw std::runtime_error("ZIP extraction unavailable: helper built without libarchive");
#endif
        }
        if (argc==4 && fs::path(argv[1])=="--wait-for-obs") {
            ors_process::waitForObs(fs::path(argv[2]).string(),fs::path(argv[3]).string()); return 0;
        }
        if (argc==7 && fs::path(argv[1])=="--install-offline" && fs::path(argv[6])=="--obs-closed") {
            installOffline(fs::path(argv[2]),normalize(fs::path(argv[3]).string()),fs::path(argv[4]),fs::path(argv[5]));
            std::cout << "Offline installation complete; verified backup retained.\n"; return 0;
        }
        if (argc==5 && fs::path(argv[1])=="--rollback-offline" && fs::path(argv[4])=="--obs-closed") {
            rollbackOffline(fs::path(argv[2]),fs::path(argv[3]));
            std::cout << "Offline rollback complete; backup retained.\n"; return 0;
        }
        require(argc==5 && fs::path(argv[1])=="--stage", "Usage: --wait-for-obs <pid> <timeout-ms>; --stage <binary> <sha256> <new-directory>; --install-offline <binary> <sha256> <target> <new-backup> --obs-closed; --rollback-offline <target> <backup> --obs-closed");
        stage(fs::path(argv[2]), normalize(fs::path(argv[3]).string()), fs::path(argv[4]));
        std::cout << "Candidate staged and SHA-256 verified. No installation changed.\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << "Updater refused: " << error.what() << '\n'; return 1;
    }
}
