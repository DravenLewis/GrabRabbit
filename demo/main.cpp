/**
 * @file demo/main.cpp
 * @brief GrabRabbit demo GUI with tabbed file and bundle explorer.
 */

#include "Assets/Bundles/AssetBundle.h"
#include "Assets/Bundles/AssetBundleRegistry.h"
#include "Assets/Core/Asset.h"
#include "Assets/Core/AssetDescriptorUtils.h"
#include "Assets/Core/ExplorerPathUtils.h"
#include "Foundation/IO/File.h"
#include "Foundation/Util/StringUtils.h"
#include "STB/stb_image.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <glad/glad.h>
#include <imgui.h>
#include <imgui_impl_opengl3.h>
#include <imgui_impl_sdl3.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#ifdef _WIN32
    #define WIN32_LEAN_AND_MEAN
    #include <windows.h>
    #include <shellapi.h>
#endif

namespace {

struct BrowserEntry {
    std::filesystem::path path;
    std::string label;
    bool isDirectory = false;
    bool opensContainer = false;
    bool isBundleCandidate = false;
    bool isUp = false;
};

struct QuickLocation {
    std::string label;
    std::filesystem::path path;
};

struct AliasLocation {
    std::string alias;
    std::filesystem::path path;
};

struct ExplorerClipboard {
    std::filesystem::path path;
    bool cutMode = false;
    bool hasData = false;

    void clear(){
        path.clear();
        cutMode = false;
        hasData = false;
    }
};

struct ExplorerTab {
    int id = 0;
    std::string title;
    std::filesystem::path currentDirectory;
    std::filesystem::path selectedPath;
    std::string status;
};

ExplorerClipboard g_clipboard;
std::vector<ExplorerTab> g_tabs;
int g_nextTabId = 1;
int g_activeTabId = -1;
bool g_showFileExtensions = false;

struct RenameDialogState {
    bool active = false;
    bool focusInput = false;
    int tabId = -1;
    std::filesystem::path targetPath;
    char nameBuffer[512] = {};
};

struct DeleteDialogState {
    bool openRequested = false;
    int tabId = -1;
    std::filesystem::path targetPath;
};

RenameDialogState g_renameDialog;
DeleteDialogState g_deleteDialog;

bool CanOperateOnTargetPath(const std::filesystem::path& targetPath);
void RequestRenameDialog(const ExplorerTab& tab, const std::filesystem::path& targetPath);
void RequestDeleteDialog(const ExplorerTab& tab, const std::filesystem::path& targetPath);

struct ImagePreviewCacheEntry {
    GLuint textureId = 0;
    int width = 0;
    int height = 0;
    bool loadAttempted = false;
    bool hasWriteTime = false;
    std::filesystem::file_time_type writeTime{};
};

std::unordered_map<std::string, ImagePreviewCacheEntry> g_imagePreviewCache;

std::string NormalizePathKey(const std::filesystem::path& path){
    return ExplorerPathUtils::NormalizePathKey(path);
}

bool SamePath(const std::filesystem::path& a, const std::filesystem::path& b){
    return ExplorerPathUtils::SamePath(a, b);
}

bool PathExists(const std::filesystem::path& path, bool* outIsDirectory = nullptr){
    return ExplorerPathUtils::PathExists(path, outIsDirectory);
}

std::filesystem::path NormalizePath(const std::filesystem::path& path){
    return ExplorerPathUtils::NormalizePath(path);
}

std::filesystem::path MakeUniqueSiblingPath(const std::filesystem::path& desiredPath){
    return ExplorerPathUtils::MakeUniqueSiblingPath(desiredPath);
}

std::filesystem::path MakeUniquePathWithSuffix(const std::filesystem::path& desiredPath, const std::string& suffix){
    return ExplorerPathUtils::MakeUniquePathWithSuffix(desiredPath, suffix);
}

bool WriteBinaryPath(const std::filesystem::path& path, const BinaryBuffer& data, std::string* outError){
    std::error_code ec;
    const std::filesystem::path parent = path.parent_path();
    if(!parent.empty()){
        std::filesystem::create_directories(parent, ec);
        if(ec){
            if(outError){
                *outError = "Failed creating directory: " + parent.generic_string();
            }
            return false;
        }
    }

    std::ofstream stream(path, std::ios::binary);
    if(!stream.is_open()){
        if(outError){
            *outError = "Failed opening file for write: " + path.generic_string();
        }
        return false;
    }

    if(!data.empty()){
        stream.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    }
    if(!stream.good()){
        if(outError){
            *outError = "Failed writing bytes to: " + path.generic_string();
        }
        return false;
    }

    return true;
}

bool OpenPathWithOS(const std::filesystem::path& path, bool reveal, std::string* outError){
    if(path.empty()){
        if(outError){
            *outError = "Path is empty.";
        }
        return false;
    }

    #ifdef _WIN32
        const std::wstring widePath = path.wstring();
        HINSTANCE result = nullptr;
        if(reveal){
            const std::wstring args = L"/select,\"" + widePath + L"\"";
            result = ShellExecuteW(nullptr, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
        }else{
            result = ShellExecuteW(nullptr, L"open", widePath.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        }
        if(reinterpret_cast<intptr_t>(result) <= 32){
            if(outError){
                *outError = "OS open failed for: " + path.generic_string();
            }
            return false;
        }
        return true;
    #else
        std::string target = path.generic_string();
        if(reveal){
            target = path.parent_path().generic_string();
        }
        target = StringUtils::ReplaceAll(target.c_str(), "\"", "\\\"");
        #if defined(__APPLE__)
            const std::string command = "open \"" + target + "\"";
        #else
            const std::string command = "xdg-open \"" + target + "\"";
        #endif
        const int code = std::system(command.c_str());
        if(code != 0){
            if(outError){
                *outError = "OS open command failed for: " + path.generic_string();
            }
            return false;
        }
        return true;
    #endif
}

bool EnsureBundleMounted(const std::filesystem::path& bundlePath, std::string* outError){
    if(AssetBundleRegistry::Instance.getBundleByPath(bundlePath)){
        return true;
    }
    return AssetBundleRegistry::Instance.mountBundle(bundlePath, outError);
}

void ReleasePreviewTexture(ImagePreviewCacheEntry& entry){
    if(entry.textureId != 0){
        glDeleteTextures(1, &entry.textureId);
        entry.textureId = 0;
    }
    entry.width = 0;
    entry.height = 0;
}

void ClearImagePreviewCache(){
    for(auto& kv : g_imagePreviewCache){
        ReleasePreviewTexture(kv.second);
    }
    g_imagePreviewCache.clear();
}

bool TryGetWriteTime(const std::filesystem::path& path, std::filesystem::file_time_type& outWriteTime){
    std::error_code ec;
    outWriteTime = std::filesystem::last_write_time(path, ec);
    return !ec;
}

bool ReadPathBytes(const std::filesystem::path& path, BinaryBuffer& outBytes, std::string* outError){
    outBytes.clear();
    if(AssetBundleRegistry::IsVirtualEntryPath(path)){
        std::filesystem::path bundlePath;
        std::string entryPath;
        bool isDirectory = false;
        if(!AssetBundleRegistry::DecodeVirtualEntryPath(path, bundlePath, entryPath, &isDirectory)){
            if(outError){
                *outError = "Virtual path decode failed: " + path.generic_string();
            }
            return false;
        }
        if(entryPath.empty() || isDirectory){
            if(outError){
                *outError = "Cannot read bytes from a virtual directory.";
            }
            return false;
        }
        std::shared_ptr<AssetBundle> bundle = AssetBundleRegistry::Instance.getBundleByPath(bundlePath);
        if(!bundle && !EnsureBundleMounted(bundlePath, outError)){
            return false;
        }
        bundle = AssetBundleRegistry::Instance.getBundleByPath(bundlePath);
        if(!bundle){
            if(outError){
                *outError = "Failed resolving mounted bundle for: " + bundlePath.generic_string();
            }
            return false;
        }
        return bundle->readEntryBytes(entryPath, outBytes, outError);
    }

    std::ifstream stream(path, std::ios::binary | std::ios::ate);
    if(!stream.is_open()){
        if(outError){
            *outError = "Failed opening file for read: " + path.generic_string();
        }
        return false;
    }

    const std::streamsize size = stream.tellg();
    if(size < 0){
        if(outError){
            *outError = "Failed determining file size: " + path.generic_string();
        }
        return false;
    }
    stream.seekg(0, std::ios::beg);
    outBytes.resize(static_cast<size_t>(size));
    if(size > 0){
        stream.read(reinterpret_cast<char*>(outBytes.data()), size);
    }
    if(!stream.good() && size > 0){
        if(outError){
            *outError = "Failed reading file bytes: " + path.generic_string();
        }
        outBytes.clear();
        return false;
    }
    return true;
}

ImagePreviewCacheEntry* ResolveImagePreview(const std::filesystem::path& path){
    if(!ExplorerPathUtils::IsImagePreviewCandidate(path)){
        return nullptr;
    }

    const std::string key = NormalizePathKey(path);
    if(key.empty()){
        return nullptr;
    }
    ImagePreviewCacheEntry& cacheEntry = g_imagePreviewCache[key];
    bool needsReload = !cacheEntry.loadAttempted;

    if(!needsReload && !AssetBundleRegistry::IsVirtualEntryPath(path)){
        std::filesystem::file_time_type nextWriteTime{};
        const bool hasWriteTime = TryGetWriteTime(path, nextWriteTime);
        if(hasWriteTime != cacheEntry.hasWriteTime || (hasWriteTime && cacheEntry.writeTime != nextWriteTime)){
            needsReload = true;
        }
    }

    if(!needsReload){
        return (cacheEntry.textureId != 0) ? &cacheEntry : nullptr;
    }

    ReleasePreviewTexture(cacheEntry);
    cacheEntry.loadAttempted = true;
    cacheEntry.hasWriteTime = false;
    cacheEntry.writeTime = {};
    if(!AssetBundleRegistry::IsVirtualEntryPath(path)){
        cacheEntry.hasWriteTime = TryGetWriteTime(path, cacheEntry.writeTime);
    }

    BinaryBuffer bytes;
    if(!ReadPathBytes(path, bytes, nullptr) || bytes.empty()){
        return nullptr;
    }

    int width = 0;
    int height = 0;
    int channels = 0;
    unsigned char* pixels = stbi_load_from_memory(
        reinterpret_cast<const stbi_uc*>(bytes.data()),
        static_cast<int>(bytes.size()),
        &width,
        &height,
        &channels,
        STBI_rgb_alpha
    );
    if(!pixels || width <= 0 || height <= 0){
        if(pixels){
            stbi_image_free(pixels);
        }
        return nullptr;
    }

    GLuint textureId = 0;
    glGenTextures(1, &textureId);
    if(textureId == 0){
        stbi_image_free(pixels);
        return nullptr;
    }

    glBindTexture(GL_TEXTURE_2D, textureId);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(
        GL_TEXTURE_2D,
        0,
        GL_RGBA8,
        width,
        height,
        0,
        GL_RGBA,
        GL_UNSIGNED_BYTE,
        pixels
    );
    glBindTexture(GL_TEXTURE_2D, 0);
    stbi_image_free(pixels);

    cacheEntry.textureId = textureId;
    cacheEntry.width = width;
    cacheEntry.height = height;
    return &cacheEntry;
}

bool OpenVirtualFileViaTemp(const std::filesystem::path& virtualPath, std::string* outError){
    BinaryBuffer bytes;
    if(!ReadPathBytes(virtualPath, bytes, outError)){
        return false;
    }

    std::filesystem::path bundlePath;
    std::string entryPath;
    if(!AssetBundleRegistry::DecodeVirtualEntryPath(virtualPath, bundlePath, entryPath)){
        if(outError){
            *outError = "Virtual path decode failed: " + virtualPath.generic_string();
        }
        return false;
    }

    const auto ticks = std::chrono::high_resolution_clock::now().time_since_epoch().count();
    const std::filesystem::path tempPath =
        std::filesystem::temp_directory_path() /
        ("GrabRabbitOpen_" + std::to_string(ticks) + "_" + std::filesystem::path(entryPath).filename().string());
    if(!WriteBinaryPath(tempPath, bytes, outError)){
        return false;
    }
    return OpenPathWithOS(tempPath, false, outError);
}

bool RemoveVirtualEntry(const std::filesystem::path& virtualPath, std::string* outError){
    std::filesystem::path bundlePath;
    std::string entryPath;
    if(!AssetBundleRegistry::DecodeVirtualEntryPath(virtualPath, bundlePath, entryPath)){
        if(outError){
            *outError = "Virtual path decode failed: " + virtualPath.generic_string();
        }
        return false;
    }
    if(entryPath.empty()){
        if(outError){
            *outError = "Cannot remove a virtual bundle root.";
        }
        return false;
    }

    std::shared_ptr<AssetBundle> bundle = AssetBundleRegistry::Instance.getBundleByPath(bundlePath);
    if(!bundle){
        if(outError){
            *outError = "Bundle is not mounted: " + bundlePath.generic_string();
        }
        return false;
    }

    if(!bundle->removeEntry(entryPath, outError) || !bundle->save(outError)){
        return false;
    }
    AssetManager::Instance.unmanageAliasAssets(bundle->aliasToken());
    return true;
}

bool CopyVirtualToPhysical(const std::filesystem::path& sourcePath,
                           bool sourceIsDirectory,
                           const std::filesystem::path& targetPath,
                           std::string* outError){
    std::filesystem::path bundlePath;
    std::string entryPath;
    if(!AssetBundleRegistry::DecodeVirtualEntryPath(sourcePath, bundlePath, entryPath)){
        if(outError){
            *outError = "Virtual path decode failed: " + sourcePath.generic_string();
        }
        return false;
    }

    std::shared_ptr<AssetBundle> bundle = AssetBundleRegistry::Instance.getBundleByPath(bundlePath);
    if(!bundle){
        if(outError){
            *outError = "Source bundle is not mounted: " + bundlePath.generic_string();
        }
        return false;
    }

    if(sourceIsDirectory){
        std::error_code ec;
        std::filesystem::create_directories(targetPath, ec);
        if(ec){
            if(outError){
                *outError = "Failed creating destination directory: " + targetPath.generic_string();
            }
            return false;
        }

        const std::string sourcePrefix = CompressedFile::NormalizeEntryPath(entryPath, true);
        for(const auto& entry : bundle->getEntries()){
            if(!sourcePrefix.empty()){
                if(entry.path != sourcePrefix && !StringUtils::BeginsWith(entry.path, sourcePrefix)){
                    continue;
                }
            }
            if(entry.path == sourcePrefix){
                continue;
            }

            const std::string relative = sourcePrefix.empty() ? entry.path : entry.path.substr(sourcePrefix.size());
            if(relative.empty()){
                continue;
            }

            const std::filesystem::path destination = targetPath / std::filesystem::path(relative);
            if(entry.kind == "directory"){
                std::filesystem::create_directories(destination, ec);
                if(ec){
                    if(outError){
                        *outError = "Failed creating destination directory: " + destination.generic_string();
                    }
                    return false;
                }
                continue;
            }

            BinaryBuffer bytes;
            if(!bundle->readEntryBytes(entry.path, bytes, outError)){
                return false;
            }
            if(!WriteBinaryPath(destination, bytes, outError)){
                return false;
            }
        }
        return true;
    }

    BinaryBuffer bytes;
    if(!bundle->readEntryBytes(entryPath, bytes, outError)){
        return false;
    }
    return WriteBinaryPath(targetPath, bytes, outError);
}

bool CopyPhysicalToPhysical(const std::filesystem::path& sourcePath,
                            bool sourceIsDirectory,
                            const std::filesystem::path& targetPath,
                            bool move,
                            std::string* outError){
    std::error_code ec;
    if(move){
        std::filesystem::rename(sourcePath, targetPath, ec);
        if(!ec){
            return true;
        }
    }

    ec.clear();
    if(sourceIsDirectory){
        std::filesystem::copy(
            sourcePath,
            targetPath,
            std::filesystem::copy_options::recursive,
            ec
        );
    }else{
        std::filesystem::create_directories(targetPath.parent_path(), ec);
        if(ec){
            if(outError){
                *outError = "Failed creating destination directory: " + targetPath.parent_path().generic_string();
            }
            return false;
        }

        std::filesystem::copy_file(
            sourcePath,
            targetPath,
            std::filesystem::copy_options::none,
            ec
        );
    }

    if(ec){
        if(outError){
            *outError = "Filesystem copy failed: " + ec.message();
        }
        return false;
    }

    if(move){
        File sourceFile(sourcePath.string());
        if(!sourceFile.deleteFile()){
            if(outError){
                *outError = "Move completed but failed to delete source: " + sourcePath.generic_string();
            }
            return false;
        }
    }

    return true;
}

bool CopyPhysicalToBundle(const std::filesystem::path& sourcePath,
                          bool sourceIsDirectory,
                          AssetBundle& targetBundle,
                          const std::string& targetEntryPath,
                          std::string* outError){
    if(sourceIsDirectory){
        const std::string rootTarget = CompressedFile::NormalizeEntryPath(targetEntryPath, true);
        if(rootTarget.empty()){
            if(outError){
                *outError = "Target bundle directory path is invalid.";
            }
            return false;
        }
        if(!targetBundle.ensureDirectory(rootTarget, outError)){
            return false;
        }

        std::error_code walkEc;
        for(const auto& entry : std::filesystem::recursive_directory_iterator(
                sourcePath,
                std::filesystem::directory_options::skip_permission_denied,
                walkEc)){
            if(walkEc){
                if(outError){
                    *outError = walkEc.message();
                }
                return false;
            }

            std::error_code relEc;
            const std::filesystem::path rel = std::filesystem::relative(entry.path(), sourcePath, relEc);
            if(relEc){
                if(outError){
                    *outError = relEc.message();
                }
                return false;
            }

            const std::filesystem::path joined = std::filesystem::path(rootTarget) / rel;
            const bool entryIsDirectory = entry.is_directory(walkEc);
            if(walkEc){
                continue;
            }

            if(entryIsDirectory){
                if(!targetBundle.ensureDirectory(joined.generic_string(), outError)){
                    return false;
                }
            }else if(entry.is_regular_file(walkEc)){
                if(!targetBundle.addOrUpdateFileFromAbsolutePath(joined.generic_string(), entry.path(), outError)){
                    return false;
                }
            }
        }
        return true;
    }

    return targetBundle.addOrUpdateFileFromAbsolutePath(
        CompressedFile::NormalizeEntryPath(targetEntryPath),
        sourcePath,
        outError
    );
}

bool CopyVirtualToBundle(const std::filesystem::path& sourcePath,
                         bool sourceIsDirectory,
                         AssetBundle& targetBundle,
                         const std::string& targetEntryPath,
                         std::string* outError){
    std::filesystem::path sourceBundlePath;
    std::string sourceEntryPath;
    if(!AssetBundleRegistry::DecodeVirtualEntryPath(sourcePath, sourceBundlePath, sourceEntryPath)){
        if(outError){
            *outError = "Virtual path decode failed: " + sourcePath.generic_string();
        }
        return false;
    }

    std::shared_ptr<AssetBundle> sourceBundle = AssetBundleRegistry::Instance.getBundleByPath(sourceBundlePath);
    if(!sourceBundle){
        if(outError){
            *outError = "Source bundle is not mounted: " + sourceBundlePath.generic_string();
        }
        return false;
    }

    if(sourceIsDirectory){
        const std::string sourcePrefix = CompressedFile::NormalizeEntryPath(sourceEntryPath, true);
        const std::string targetPrefix = CompressedFile::NormalizeEntryPath(targetEntryPath, true);
        if(targetPrefix.empty()){
            if(outError){
                *outError = "Target bundle directory path is invalid.";
            }
            return false;
        }

        if(!targetBundle.ensureDirectory(targetPrefix, outError)){
            return false;
        }

        for(const auto& entry : sourceBundle->getEntries()){
            if(!sourcePrefix.empty()){
                if(entry.path != sourcePrefix && !StringUtils::BeginsWith(entry.path, sourcePrefix)){
                    continue;
                }
            }
            if(entry.path == sourcePrefix){
                continue;
            }

            const std::string relative = sourcePrefix.empty() ? entry.path : entry.path.substr(sourcePrefix.size());
            if(relative.empty()){
                continue;
            }

            const std::filesystem::path destination = std::filesystem::path(targetPrefix) / std::filesystem::path(relative);
            if(entry.kind == "directory"){
                if(!targetBundle.ensureDirectory(destination.generic_string(), outError)){
                    return false;
                }
                continue;
            }

            BinaryBuffer bytes;
            if(!sourceBundle->readEntryBytes(entry.path, bytes, outError)){
                return false;
            }
            if(!targetBundle.addOrUpdateFileFromBuffer(
                    destination.generic_string(),
                    bytes,
                    AssetDescriptorUtils::AbsolutePathToAssetRef(sourcePath),
                    outError)){
                return false;
            }
        }
        return true;
    }

    BinaryBuffer bytes;
    if(!sourceBundle->readEntryBytes(sourceEntryPath, bytes, outError)){
        return false;
    }

    return targetBundle.addOrUpdateFileFromBuffer(
        CompressedFile::NormalizeEntryPath(targetEntryPath),
        bytes,
        AssetDescriptorUtils::AbsolutePathToAssetRef(sourcePath),
        outError
    );
}

bool CreateNewFolder(ExplorerTab& tab, std::string* outError){
    const std::filesystem::path folderPath = MakeUniqueSiblingPath(tab.currentDirectory / "New Folder");

    std::filesystem::path bundlePath;
    std::string entryPath;
    if(AssetBundleRegistry::DecodeVirtualEntryPath(folderPath, bundlePath, entryPath)){
        std::shared_ptr<AssetBundle> bundle = AssetBundleRegistry::Instance.getBundleByPath(bundlePath);
        if(!bundle){
            if(outError){
                *outError = "Bundle is not mounted: " + bundlePath.generic_string();
            }
            return false;
        }

        if(!bundle->ensureDirectory(entryPath, outError) || !bundle->save(outError)){
            return false;
        }
        AssetManager::Instance.unmanageAliasAssets(bundle->aliasToken());
        tab.selectedPath = folderPath;
        ClearImagePreviewCache();
        return true;
    }

    std::error_code ec;
    std::filesystem::create_directories(folderPath, ec);
    if(ec){
        if(outError){
            *outError = "Failed to create folder: " + folderPath.generic_string();
        }
        return false;
    }

    tab.selectedPath = folderPath;
    ClearImagePreviewCache();
    return true;
}

bool CreateNewFile(ExplorerTab& tab, std::string* outError){
    const std::filesystem::path filePath = MakeUniqueSiblingPath(tab.currentDirectory / "NewFile.txt");
    if(!AssetDescriptorUtils::WriteTextPath(filePath, "", outError)){
        return false;
    }
    tab.selectedPath = filePath;
    RequestRenameDialog(tab, filePath);
    ClearImagePreviewCache();
    return true;
}

bool CreateNewBundle(ExplorerTab& tab, std::string* outError){
    if(AssetBundleRegistry::IsVirtualEntryPath(tab.currentDirectory)){
        if(outError){
            *outError = "Nested bundle creation inside bundle views is not supported.";
        }
        return false;
    }

    const std::filesystem::path bundlePath =
        MakeUniquePathWithSuffix(tab.currentDirectory / "NewBundle.bundle.asset", ".bundle.asset");
    std::shared_ptr<AssetBundle> bundle = std::make_shared<AssetBundle>();
    if(!bundle){
        if(outError){
            *outError = "Failed allocating bundle instance.";
        }
        return false;
    }

    const std::string alias = bundlePath.stem().stem().string();
    if(!bundle->createEmpty(bundlePath, alias, outError)){
        return false;
    }

    std::string mountError;
    AssetBundleRegistry::Instance.mountBundle(bundlePath, &mountError);
    if(mountError.empty()){
        tab.currentDirectory = AssetBundleRegistry::MakeVirtualEntryPath(bundlePath, "", true);
    }else{
        tab.currentDirectory = bundlePath.parent_path();
        if(outError){
            *outError = "Bundle created but mount failed: " + mountError;
        }
    }
    tab.selectedPath = bundlePath;
    ClearImagePreviewCache();
    return mountError.empty();
}

bool DeletePathFromExplorer(ExplorerTab& tab, const std::filesystem::path& targetPath, std::string* outError){
    std::filesystem::path bundlePath;
    std::string entryPath;
    if(AssetBundleRegistry::DecodeVirtualEntryPath(targetPath, bundlePath, entryPath)){
        if(entryPath.empty()){
            if(outError){
                *outError = "Cannot delete virtual bundle root.";
            }
            return false;
        }

        std::shared_ptr<AssetBundle> bundle = AssetBundleRegistry::Instance.getBundleByPath(bundlePath);
        if(!bundle){
            if(outError){
                *outError = "Bundle is not mounted: " + bundlePath.generic_string();
            }
            return false;
        }
        if(!bundle->removeEntry(entryPath, outError) || !bundle->save(outError)){
            return false;
        }
        AssetManager::Instance.unmanageAliasAssets(bundle->aliasToken());
    }else{
        File targetFile(targetPath.string());
        if(!targetFile.deleteFile()){
            if(outError){
                *outError = "Delete failed for: " + targetPath.generic_string();
            }
            return false;
        }
    }

    if(SamePath(tab.selectedPath, targetPath)){
        tab.selectedPath.clear();
    }
    if(SamePath(tab.currentDirectory, targetPath)){
        tab.currentDirectory = targetPath.parent_path();
    }
    ClearImagePreviewCache();
    return true;
}

bool OpenTarget(ExplorerTab& tab, const std::filesystem::path& path, std::string* outError){
    bool isDirectory = false;
    if(!PathExists(path, &isDirectory)){
        if(outError){
            *outError = "Path no longer exists: " + path.generic_string();
        }
        return false;
    }

    if(isDirectory){
        tab.currentDirectory = path;
        tab.selectedPath.clear();
        return true;
    }

    if(AssetBundleRegistry::IsVirtualEntryPath(path)){
        return OpenVirtualFileViaTemp(path, outError);
    }

    if(ExplorerPathUtils::IsBundleCandidatePath(path)){
        if(!EnsureBundleMounted(path, outError)){
            return false;
        }
        tab.currentDirectory = AssetBundleRegistry::MakeVirtualEntryPath(path, "", true);
        tab.selectedPath.clear();
        return true;
    }

    return OpenPathWithOS(path, false, outError);
}

bool RevealTarget(const std::filesystem::path& path, std::string* outError){
    std::filesystem::path revealPath = path;
    if(AssetBundleRegistry::IsVirtualEntryPath(path)){
        std::filesystem::path bundlePath;
        std::string entryPath;
        if(!AssetBundleRegistry::DecodeVirtualEntryPath(path, bundlePath, entryPath)){
            if(outError){
                *outError = "Failed decoding virtual path for reveal.";
            }
            return false;
        }
        revealPath = bundlePath;
    }
    return OpenPathWithOS(revealPath, true, outError);
}

bool PasteClipboard(ExplorerTab& tab, std::string* outError){
    if(!g_clipboard.hasData){
        if(outError){
            *outError = "Clipboard is empty.";
        }
        return false;
    }

    const std::filesystem::path sourcePath = g_clipboard.path;
    bool sourceIsDirectory = false;
    if(!PathExists(sourcePath, &sourceIsDirectory)){
        if(outError){
            *outError = "Clipboard source no longer exists: " + sourcePath.generic_string();
        }
        g_clipboard.clear();
        return false;
    }

    const std::filesystem::path targetPath = MakeUniqueSiblingPath(tab.currentDirectory / sourcePath.filename());
    const bool targetIsVirtual = AssetBundleRegistry::IsVirtualEntryPath(tab.currentDirectory);
    const bool sourceIsVirtual = AssetBundleRegistry::IsVirtualEntryPath(sourcePath);

    if(targetIsVirtual){
        std::filesystem::path targetBundlePath;
        std::string targetEntryPathRaw;
        if(!AssetBundleRegistry::DecodeVirtualEntryPath(targetPath, targetBundlePath, targetEntryPathRaw)){
            if(outError){
                *outError = "Failed decoding destination bundle path.";
            }
            return false;
        }

        std::shared_ptr<AssetBundle> targetBundle = AssetBundleRegistry::Instance.getBundleByPath(targetBundlePath);
        if(!targetBundle){
            if(outError){
                *outError = "Destination bundle is not mounted: " + targetBundlePath.generic_string();
            }
            return false;
        }

        const std::string targetEntryPath = sourceIsDirectory
            ? CompressedFile::NormalizeEntryPath(targetEntryPathRaw, true)
            : CompressedFile::NormalizeEntryPath(targetEntryPathRaw);
        if(targetEntryPath.empty()){
            if(outError){
                *outError = "Destination bundle entry path is invalid.";
            }
            return false;
        }

        const bool copied = sourceIsVirtual
            ? CopyVirtualToBundle(sourcePath, sourceIsDirectory, *targetBundle, targetEntryPath, outError)
            : CopyPhysicalToBundle(sourcePath, sourceIsDirectory, *targetBundle, targetEntryPath, outError);
        if(!copied){
            return false;
        }

        if(!targetBundle->save(outError)){
            return false;
        }
        AssetManager::Instance.unmanageAliasAssets(targetBundle->aliasToken());

        if(g_clipboard.cutMode){
            if(sourceIsVirtual){
                if(!SamePath(sourcePath, targetPath) && !RemoveVirtualEntry(sourcePath, outError)){
                    return false;
                }
            }else{
                File sourceFile(sourcePath.string());
                if(!sourceFile.deleteFile()){
                    if(outError){
                        *outError = "Paste succeeded but source delete failed: " + sourcePath.generic_string();
                    }
                    return false;
                }
            }
            g_clipboard.clear();
        }

        tab.selectedPath = targetPath;
        if(sourceIsDirectory || AssetBundle::IsBundlePath(sourcePath) || AssetBundle::IsBundlePath(targetPath)){
            AssetBundleRegistry::Instance.scanKnownLocations(nullptr);
        }
        ClearImagePreviewCache();
        return true;
    }

    const bool copied = sourceIsVirtual
        ? CopyVirtualToPhysical(sourcePath, sourceIsDirectory, targetPath, outError)
        : CopyPhysicalToPhysical(sourcePath, sourceIsDirectory, targetPath, g_clipboard.cutMode, outError);
    if(!copied){
        return false;
    }

    if(g_clipboard.cutMode && sourceIsVirtual){
        if(!RemoveVirtualEntry(sourcePath, outError)){
            return false;
        }
        g_clipboard.clear();
    }else if(g_clipboard.cutMode && !sourceIsVirtual){
        g_clipboard.clear();
    }

    tab.selectedPath = targetPath;
    if(sourceIsDirectory || AssetBundle::IsBundlePath(sourcePath) || AssetBundle::IsBundlePath(targetPath)){
        AssetBundleRegistry::Instance.scanKnownLocations(nullptr);
    }
    ClearImagePreviewCache();
    return true;
}

void EnsureCurrentDirectoryValid(ExplorerTab& tab){
    if(tab.currentDirectory.empty()){
        tab.currentDirectory = std::filesystem::path(File::GetCWD());
    }

    bool isDirectory = false;
    if(PathExists(tab.currentDirectory, &isDirectory) && isDirectory){
        return;
    }

    if(ExplorerPathUtils::IsBundleCandidatePath(tab.currentDirectory)){
        std::string mountError;
        if(EnsureBundleMounted(tab.currentDirectory, &mountError)){
            tab.currentDirectory = AssetBundleRegistry::MakeVirtualEntryPath(tab.currentDirectory, "", true);
            return;
        }
    }

    if(AssetBundleRegistry::IsVirtualEntryPath(tab.currentDirectory)){
        std::filesystem::path bundlePath;
        std::string entryPath;
        if(AssetBundleRegistry::DecodeVirtualEntryPath(tab.currentDirectory, bundlePath, entryPath)){
            if(!entryPath.empty()){
                const std::string parentEntry = std::filesystem::path(entryPath).parent_path().generic_string();
                tab.currentDirectory = AssetBundleRegistry::MakeVirtualEntryPath(bundlePath, parentEntry, true);
                return;
            }

            tab.currentDirectory = bundlePath.parent_path();
            return;
        }
    }

    std::error_code ec;
    tab.currentDirectory = std::filesystem::current_path(ec);
    if(ec){
        tab.currentDirectory = std::filesystem::path(File::GetCWD());
    }
}

void NavigateUp(ExplorerTab& tab){
    if(AssetBundleRegistry::IsVirtualEntryPath(tab.currentDirectory)){
        std::filesystem::path bundlePath;
        std::string entryPath;
        if(AssetBundleRegistry::DecodeVirtualEntryPath(tab.currentDirectory, bundlePath, entryPath)){
            if(entryPath.empty()){
                tab.currentDirectory = bundlePath.parent_path();
            }else{
                const std::string normalized = CompressedFile::NormalizeEntryPath(entryPath, true);
                std::string parentEntry = normalized;
                if(!parentEntry.empty() && parentEntry.back() == '/'){
                    parentEntry.pop_back();
                }
                parentEntry = std::filesystem::path(parentEntry).parent_path().generic_string();
                tab.currentDirectory = AssetBundleRegistry::MakeVirtualEntryPath(bundlePath, parentEntry, true);
            }
        }
    }else{
        const std::filesystem::path parent = tab.currentDirectory.parent_path();
        if(!parent.empty() && parent != tab.currentDirectory){
            tab.currentDirectory = parent;
        }
    }
    tab.selectedPath.clear();
}

void CollectBrowserEntries(ExplorerTab& tab, std::vector<BrowserEntry>& outEntries, std::string* outError){
    outEntries.clear();
    EnsureCurrentDirectoryValid(tab);

    if(AssetBundleRegistry::IsVirtualEntryPath(tab.currentDirectory)){
        std::filesystem::path bundlePath;
        std::string currentEntryPath;
        bool currentIsDirectory = false;
        if(!AssetBundleRegistry::DecodeVirtualEntryPath(tab.currentDirectory, bundlePath, currentEntryPath, &currentIsDirectory)){
            if(outError){
                *outError = "Failed decoding virtual current directory.";
            }
            return;
        }

        if(!EnsureBundleMounted(bundlePath, outError)){
            return;
        }
        std::shared_ptr<AssetBundle> bundle = AssetBundleRegistry::Instance.getBundleByPath(bundlePath);
        if(!bundle){
            if(outError){
                *outError = "Bundle is not mounted: " + bundlePath.generic_string();
            }
            return;
        }

        BrowserEntry upEntry;
        upEntry.isDirectory = true;
        upEntry.isUp = true;
        upEntry.opensContainer = true;
        upEntry.isBundleCandidate = false;
        upEntry.label = "..";
        if(currentEntryPath.empty()){
            upEntry.path = bundlePath.parent_path();
        }else{
            std::string normalizedCurrent = CompressedFile::NormalizeEntryPath(currentEntryPath, true);
            if(!normalizedCurrent.empty() && normalizedCurrent.back() == '/'){
                normalizedCurrent.pop_back();
            }
            const std::string parentEntry = std::filesystem::path(normalizedCurrent).parent_path().generic_string();
            upEntry.path = AssetBundleRegistry::MakeVirtualEntryPath(bundlePath, parentEntry, true);
        }
        outEntries.push_back(upEntry);

        std::string normalizedCurrent = CompressedFile::NormalizeEntryPath(currentEntryPath, true);
        if(!normalizedCurrent.empty() && normalizedCurrent.back() == '/'){
            normalizedCurrent.pop_back();
        }

        for(const auto& manifestEntry : bundle->getEntries()){
            const bool entryIsDirectory = (manifestEntry.kind == "directory");
            std::string displayPath = manifestEntry.path;
            if(entryIsDirectory && !displayPath.empty() && displayPath.back() == '/'){
                displayPath.pop_back();
            }
            if(displayPath.empty()){
                continue;
            }

            const std::string parentDir = std::filesystem::path(displayPath).parent_path().generic_string();
            if(normalizedCurrent.empty()){
                if(!parentDir.empty() && parentDir != "."){
                    continue;
                }
            }else if(parentDir != normalizedCurrent){
                continue;
            }

            BrowserEntry browserEntry;
            browserEntry.isDirectory = entryIsDirectory;
            browserEntry.opensContainer = entryIsDirectory;
            browserEntry.isBundleCandidate = false;
            browserEntry.isUp = false;
            browserEntry.label = std::filesystem::path(displayPath).filename().string();
            browserEntry.path = AssetBundleRegistry::MakeVirtualEntryPath(bundlePath, manifestEntry.path, entryIsDirectory);
            outEntries.push_back(browserEntry);
        }
    }else{
        const std::filesystem::path normalizedCurrent = NormalizePath(tab.currentDirectory);
        const std::filesystem::path parent = normalizedCurrent.parent_path();
        if(!parent.empty() && parent != normalizedCurrent){
            BrowserEntry upEntry;
            upEntry.path = parent;
            upEntry.label = "..";
            upEntry.isDirectory = true;
            upEntry.opensContainer = true;
            upEntry.isBundleCandidate = false;
            upEntry.isUp = true;
            outEntries.push_back(upEntry);
        }

        std::error_code ec;
        for(const auto& entry : std::filesystem::directory_iterator(
                normalizedCurrent,
                std::filesystem::directory_options::skip_permission_denied,
                ec)){
            if(ec){
                break;
            }

            const bool entryIsDirectory = entry.is_directory(ec);
            if(ec){
                ec.clear();
                continue;
            }

            BrowserEntry browserEntry;
            browserEntry.path = entry.path().lexically_normal();
            browserEntry.label = browserEntry.path.filename().string();
            browserEntry.isDirectory = entryIsDirectory;
            browserEntry.isBundleCandidate = ExplorerPathUtils::IsBundleCandidatePath(browserEntry.path);
            browserEntry.opensContainer = entryIsDirectory || browserEntry.isBundleCandidate;
            browserEntry.isUp = false;
            outEntries.push_back(browserEntry);
        }
    }

    std::sort(outEntries.begin(), outEntries.end(), [](const BrowserEntry& a, const BrowserEntry& b){
        if(a.isUp != b.isUp){
            return a.isUp;
        }
        if(a.isDirectory != b.isDirectory){
            return a.isDirectory > b.isDirectory;
        }
        return StringUtils::ToLowerCase(a.label) < StringUtils::ToLowerCase(b.label);
    });
}

std::filesystem::path TryGetUserHomePath(){
    #ifdef _WIN32
        const char* userProfile = std::getenv("USERPROFILE");
        if(userProfile && *userProfile){
            return std::filesystem::path(userProfile);
        }
        const char* homeDrive = std::getenv("HOMEDRIVE");
        const char* homePath = std::getenv("HOMEPATH");
        if(homeDrive && homePath){
            return std::filesystem::path(std::string(homeDrive) + std::string(homePath));
        }
    #else
        const char* home = std::getenv("HOME");
        if(home && *home){
            return std::filesystem::path(home);
        }
    #endif
    return std::filesystem::path();
}

void CollectQuickLocations(std::vector<QuickLocation>& outQuickLocations, std::vector<AliasLocation>& outAliasLocations){
    outQuickLocations.clear();
    outAliasLocations.clear();

    std::set<std::string> seenQuickPaths;
    auto pushQuick = [&](const std::string& label, const std::filesystem::path& path){
        bool isDirectory = false;
        if(path.empty() || !PathExists(path, &isDirectory) || !isDirectory){
            return;
        }
        const std::string key = NormalizePathKey(path);
        if(key.empty() || !seenQuickPaths.insert(key).second){
            return;
        }
        outQuickLocations.push_back({label, NormalizePath(path)});
    };

    std::filesystem::path rootAliasPath;
    if(AssetManager::Instance.tryResolveAbsolutePath("@root", rootAliasPath, nullptr)){
        pushQuick("@root (Process)", rootAliasPath);
    }

    std::error_code cwdEc;
    pushQuick("Current Working Directory", std::filesystem::current_path(cwdEc));
    pushQuick("User Home", TryGetUserHomePath());

    #ifdef _WIN32
        for(char drive = 'A'; drive <= 'Z'; ++drive){
            std::string driveRoot;
            driveRoot.push_back(drive);
            driveRoot += ":\\";
            pushQuick(std::string("Drive ") + drive + ":", std::filesystem::path(driveRoot));
        }
    #else
        pushQuick("/", std::filesystem::path("/"));
        pushQuick("/home", std::filesystem::path("/home"));
    #endif

    std::vector<std::pair<std::string, std::filesystem::path>> aliasEntries;
    AssetManager::Instance.collectAliasDirectoryEntries(aliasEntries);
    std::sort(aliasEntries.begin(), aliasEntries.end(), [](const auto& a, const auto& b){
        return StringUtils::ToLowerCase(a.first) < StringUtils::ToLowerCase(b.first);
    });

    for(const auto& aliasEntry : aliasEntries){
        bool isDirectory = false;
        if(!PathExists(aliasEntry.second, &isDirectory) || !isDirectory){
            continue;
        }
        outAliasLocations.push_back({aliasEntry.first, NormalizePath(aliasEntry.second)});
    }
}

void DrawExplorerContextMenu(ExplorerTab& tab, const std::filesystem::path& targetPath, bool hasTarget){
    std::string operationError;

    bool canTarget = hasTarget;
    bool targetIsDirectory = false;
    if(canTarget){
        canTarget = PathExists(targetPath, &targetIsDirectory);
    }

    if(canTarget && ImGui::MenuItem("Open", "Enter")){
        if(!OpenTarget(tab, targetPath, &operationError)){
            tab.status = operationError;
        }else{
            tab.status.clear();
        }
    }

    const bool canOperateTarget = canTarget && CanOperateOnTargetPath(targetPath);
    if(ImGui::MenuItem("Rename", "F2", false, canOperateTarget)){
        RequestRenameDialog(tab, targetPath);
    }

    if(!hasTarget){
        if(ImGui::BeginMenu("New")){
            if(ImGui::MenuItem("File")){
                if(!CreateNewFile(tab, &operationError)){
                    tab.status = operationError;
                }else{
                    tab.status.clear();
                }
            }
            if(ImGui::MenuItem("Folder")){
                if(!CreateNewFolder(tab, &operationError)){
                    tab.status = operationError;
                }else{
                    tab.status.clear();
                }
            }
            const bool canCreateBundle = !AssetBundleRegistry::IsVirtualEntryPath(tab.currentDirectory);
            if(ImGui::MenuItem("Bundle", nullptr, false, canCreateBundle)){
                if(!CreateNewBundle(tab, &operationError)){
                    tab.status = operationError;
                }else{
                    tab.status.clear();
                }
            }
            ImGui::EndMenu();
        }
    }

    if(ImGui::MenuItem("Cut", "Ctrl+X", false, canTarget)){
        g_clipboard.path = targetPath;
        g_clipboard.cutMode = true;
        g_clipboard.hasData = true;
        tab.status.clear();
    }
    if(ImGui::MenuItem("Copy", "Ctrl+C", false, canTarget)){
        g_clipboard.path = targetPath;
        g_clipboard.cutMode = false;
        g_clipboard.hasData = true;
        tab.status.clear();
    }
    if(ImGui::MenuItem("Paste", "Ctrl+V", false, g_clipboard.hasData)){
        if(!PasteClipboard(tab, &operationError)){
            tab.status = operationError;
        }else{
            tab.status.clear();
        }
    }
    if(ImGui::MenuItem("Delete", "Del", false, canOperateTarget)){
        RequestDeleteDialog(tab, targetPath);
    }
    if(ImGui::MenuItem("Reveal in File Explorer", nullptr, false, canTarget)){
        if(!RevealTarget(targetPath, &operationError)){
            tab.status = operationError;
        }else{
            tab.status.clear();
        }
    }
}

void DrawQuickPanel(ExplorerTab& tab){
    std::vector<QuickLocation> quickLocations;
    std::vector<AliasLocation> aliasLocations;
    CollectQuickLocations(quickLocations, aliasLocations);

    ImGui::TextUnformatted("Quick Panel");
    ImGui::SeparatorText("System Locations");

    if(quickLocations.empty()){
        ImGui::TextDisabled("No valid system locations.");
    }else{
        for(const auto& location : quickLocations){
            const bool selected = SamePath(tab.currentDirectory, location.path);
            const std::string label = location.label + "##quick_" + location.path.generic_string();
            if(ImGui::Selectable(label.c_str(), selected)){
                tab.currentDirectory = location.path;
                tab.selectedPath.clear();
                tab.status.clear();
            }
            if(ImGui::IsItemHovered()){
                ImGui::SetTooltip("%s", location.path.generic_string().c_str());
            }
        }
    }

    ImGui::SeparatorText("Known Alias Directories");
    if(aliasLocations.empty()){
        ImGui::TextDisabled("No alias directories are assigned.");
    }else{
        for(const auto& aliasLocation : aliasLocations){
            const bool selected = SamePath(tab.currentDirectory, aliasLocation.path);
            const std::string label = aliasLocation.alias + "##alias_" + aliasLocation.path.generic_string();
            if(ImGui::Selectable(label.c_str(), selected)){
                tab.currentDirectory = aliasLocation.path;
                tab.selectedPath.clear();
                tab.status.clear();
            }
            if(ImGui::IsItemHovered()){
                ImGui::SetTooltip("%s", aliasLocation.path.generic_string().c_str());
            }
        }
    }
}

void DrawCenteredTextureInSquare(ImDrawList* drawList,
                                 GLuint textureId,
                                 int textureWidth,
                                 int textureHeight,
                                 const ImVec2& squareMin,
                                 float squareSide){
    if(!drawList || textureId == 0 || squareSide <= 0.0f){
        return;
    }

    float drawWidth = squareSide;
    float drawHeight = squareSide;
    if(textureWidth > 0 && textureHeight > 0){
        const float widthScale = squareSide / static_cast<float>(textureWidth);
        const float heightScale = squareSide / static_cast<float>(textureHeight);
        const float scale = std::min(widthScale, heightScale);
        drawWidth = static_cast<float>(textureWidth) * scale;
        drawHeight = static_cast<float>(textureHeight) * scale;
    }

    const ImVec2 drawMin(
        squareMin.x + ((squareSide - drawWidth) * 0.5f),
        squareMin.y + ((squareSide - drawHeight) * 0.5f)
    );
    const ImVec2 drawMax(drawMin.x + drawWidth, drawMin.y + drawHeight);
    drawList->AddImage((ImTextureID)(intptr_t)textureId, drawMin, drawMax, ImVec2(0.0f, 1.0f), ImVec2(1.0f, 0.0f));
}

const char* BrowserEntryGlyph(const BrowserEntry& entry){
    if(entry.isUp){
        return "UP";
    }
    if(entry.isDirectory){
        return "DIR";
    }
    if(entry.isBundleCandidate){
        return "BND";
    }
    if(ExplorerPathUtils::IsImagePreviewCandidate(entry.path)){
        return "IMG";
    }
    return "FIL";
}

ImU32 BrowserEntryColor(const BrowserEntry& entry, bool bundleViewActive){
    if(entry.isUp){
        return bundleViewActive ? IM_COL32(86, 126, 182, 255) : IM_COL32(86, 86, 86, 255);
    }
    if(entry.isDirectory){
        return bundleViewActive ? IM_COL32(70, 122, 198, 255) : IM_COL32(78, 108, 168, 255);
    }
    if(entry.isBundleCandidate){
        return IM_COL32(62, 140, 220, 255);
    }
    if(ExplorerPathUtils::IsImagePreviewCandidate(entry.path)){
        return IM_COL32(76, 170, 110, 255);
    }
    return bundleViewActive ? IM_COL32(86, 100, 120, 255) : IM_COL32(112, 112, 112, 255);
}

std::string TrimFileExtensions(const std::string& filename){
    if(filename.empty()){
        return filename;
    }
    if(filename[0] == '.' && filename.find('.', 1) == std::string::npos){
        return filename;
    }

    std::string trimmed = filename;
    while(true){
        const size_t dotPos = trimmed.find_last_of('.');
        if(dotPos == std::string::npos || dotPos == 0){
            break;
        }
        trimmed.erase(dotPos);
    }
    return trimmed.empty() ? filename : trimmed;
}

std::string BuildEntryDisplayLabel(const BrowserEntry& entry){
    if(entry.isUp){
        return "..";
    }
    if(entry.isDirectory || g_showFileExtensions){
        return entry.label;
    }
    return TrimFileExtensions(entry.label);
}

std::string TruncateLabelToWidth(const std::string& label, float maxWidth){
    if(label.empty() || maxWidth <= 0.0f){
        return label;
    }
    if(ImGui::CalcTextSize(label.c_str()).x <= maxWidth){
        return label;
    }

    const std::string ellipsis = "...";
    if(ImGui::CalcTextSize(ellipsis.c_str()).x > maxWidth){
        return ellipsis;
    }

    std::string trimmed = label;
    while(!trimmed.empty()){
        trimmed.pop_back();
        const std::string candidate = trimmed + ellipsis;
        if(ImGui::CalcTextSize(candidate.c_str()).x <= maxWidth){
            return candidate;
        }
    }
    return ellipsis;
}

void CopyToFixedBuffer(char* dst, size_t dstSize, const std::string& value){
    if(!dst || dstSize == 0){
        return;
    }
    std::snprintf(dst, dstSize, "%s", value.c_str());
}

void SplitFilenameHiddenSuffix(const std::string& filename, std::string& outBase, std::string& outSuffix){
    outBase = filename;
    outSuffix.clear();
    if(filename.empty()){
        return;
    }
    if(filename[0] == '.' && filename.find('.', 1) == std::string::npos){
        return;
    }

    while(true){
        const size_t dotPos = outBase.find_last_of('.');
        if(dotPos == std::string::npos || dotPos == 0){
            break;
        }
        outBase.erase(dotPos);
    }
    if(outBase.empty()){
        outBase = filename;
        return;
    }

    if(outBase.size() < filename.size()){
        outSuffix = filename.substr(outBase.size());
    }
}

std::string ResolveRenameTargetName(const std::filesystem::path& targetPath,
                                    bool targetIsDirectory,
                                    const std::string& requestedName,
                                    std::string* outError){
    std::string trimmed = StringUtils::Trim(requestedName);
    if(trimmed.empty()){
        if(outError){
            *outError = "Name cannot be empty.";
        }
        return std::string();
    }
    if(trimmed == "." || trimmed == ".."){
        if(outError){
            *outError = "Name is invalid.";
        }
        return std::string();
    }
    if(trimmed.find('/') != std::string::npos || trimmed.find('\\') != std::string::npos){
        if(outError){
            *outError = "Name cannot include path separators.";
        }
        return std::string();
    }

    if(targetIsDirectory || g_showFileExtensions){
        return trimmed;
    }
    if(trimmed.find('.') != std::string::npos){
        return trimmed;
    }

    std::string baseName;
    std::string suffix;
    SplitFilenameHiddenSuffix(targetPath.filename().string(), baseName, suffix);
    if(suffix.empty()){
        return trimmed;
    }
    return trimmed + suffix;
}

void UpdatePathsAfterRename(ExplorerTab& tab,
                            const std::filesystem::path& oldPath,
                            const std::filesystem::path& newPath,
                            bool renamedDirectory){
    if(SamePath(tab.selectedPath, oldPath)){
        tab.selectedPath = newPath;
    }

    if(!renamedDirectory){
        if(SamePath(tab.currentDirectory, oldPath)){
            tab.currentDirectory = newPath.parent_path();
        }
        return;
    }

    const std::string oldKey = NormalizePath(oldPath).generic_string();
    const std::string newKey = NormalizePath(newPath).generic_string();
    const std::string currentKey = NormalizePath(tab.currentDirectory).generic_string();
    if(currentKey == oldKey){
        tab.currentDirectory = newPath;
        return;
    }

    const std::string oldPrefix = oldKey + "/";
    if(StringUtils::BeginsWith(currentKey, oldPrefix)){
        tab.currentDirectory = std::filesystem::path(newKey + currentKey.substr(oldKey.size()));
    }
}

bool RenamePathFromExplorer(ExplorerTab& tab,
                            const std::filesystem::path& targetPath,
                            const std::string& requestedName,
                            std::string* outError){
    bool targetIsDirectory = false;
    if(!PathExists(targetPath, &targetIsDirectory)){
        if(outError){
            *outError = "Path no longer exists: " + targetPath.generic_string();
        }
        return false;
    }

    const std::string resolvedName = ResolveRenameTargetName(targetPath, targetIsDirectory, requestedName, outError);
    if(resolvedName.empty()){
        return false;
    }

    if(AssetBundleRegistry::IsVirtualEntryPath(targetPath)){
        std::filesystem::path bundlePath;
        std::string entryPath;
        bool isVirtualDirectory = false;
        if(!AssetBundleRegistry::DecodeVirtualEntryPath(targetPath, bundlePath, entryPath, &isVirtualDirectory)){
            if(outError){
                *outError = "Virtual path decode failed: " + targetPath.generic_string();
            }
            return false;
        }
        if(entryPath.empty()){
            if(outError){
                *outError = "Cannot rename virtual bundle root.";
            }
            return false;
        }

        std::string normalizedOld = isVirtualDirectory
            ? CompressedFile::NormalizeEntryPath(entryPath, true)
            : CompressedFile::NormalizeEntryPath(entryPath);
        if(normalizedOld.empty()){
            if(outError){
                *outError = "Source bundle entry path is invalid.";
            }
            return false;
        }

        std::string parentEntry = normalizedOld;
        if(isVirtualDirectory && !parentEntry.empty() && parentEntry.back() == '/'){
            parentEntry.pop_back();
        }
        parentEntry = std::filesystem::path(parentEntry).parent_path().generic_string();
        const std::string rawNewEntry = parentEntry.empty()
            ? resolvedName
            : (std::filesystem::path(parentEntry) / resolvedName).generic_string();
        const std::string normalizedNew = isVirtualDirectory
            ? CompressedFile::NormalizeEntryPath(rawNewEntry, true)
            : CompressedFile::NormalizeEntryPath(rawNewEntry);
        if(normalizedNew.empty()){
            if(outError){
                *outError = "Target bundle entry path is invalid.";
            }
            return false;
        }
        if(normalizedNew == normalizedOld){
            return true;
        }

        const std::filesystem::path newPath =
            AssetBundleRegistry::MakeVirtualEntryPath(bundlePath, normalizedNew, isVirtualDirectory);
        if(PathExists(newPath)){
            if(outError){
                *outError = "Target name already exists.";
            }
            return false;
        }

        std::shared_ptr<AssetBundle> bundle = AssetBundleRegistry::Instance.getBundleByPath(bundlePath);
        if(!bundle){
            if(outError){
                *outError = "Bundle is not mounted: " + bundlePath.generic_string();
            }
            return false;
        }
        if(!bundle->renameEntry(entryPath, normalizedNew, outError) || !bundle->save(outError)){
            return false;
        }
        AssetManager::Instance.unmanageAliasAssets(bundle->aliasToken());
        UpdatePathsAfterRename(tab, targetPath, newPath, isVirtualDirectory);
        ClearImagePreviewCache();
        return true;
    }

    const std::filesystem::path newPath = targetPath.parent_path() / resolvedName;
    if(SamePath(newPath, targetPath)){
        return true;
    }
    if(PathExists(newPath)){
        if(outError){
            *outError = "Target name already exists.";
        }
        return false;
    }

    std::error_code ec;
    std::filesystem::rename(targetPath, newPath, ec);
    if(ec){
        if(outError){
            *outError = "Rename failed: " + ec.message();
        }
        return false;
    }

    UpdatePathsAfterRename(tab, targetPath, newPath, targetIsDirectory);
    if(targetIsDirectory || AssetBundle::IsBundlePath(targetPath) || AssetBundle::IsBundlePath(newPath)){
        AssetBundleRegistry::Instance.scanKnownLocations(nullptr);
    }
    ClearImagePreviewCache();
    return true;
}

void ClearRenameDialog(){
    g_renameDialog = RenameDialogState{};
}

void ClearDeleteDialog(){
    g_deleteDialog = DeleteDialogState{};
}

void RequestRenameDialog(const ExplorerTab& tab, const std::filesystem::path& targetPath){
    bool isDirectory = false;
    if(!PathExists(targetPath, &isDirectory) || !CanOperateOnTargetPath(targetPath)){
        return;
    }

    std::string initialName = targetPath.filename().string();
    if(!isDirectory && !g_showFileExtensions){
        initialName = TrimFileExtensions(initialName);
    }

    g_renameDialog.active = true;
    g_renameDialog.focusInput = true;
    g_renameDialog.tabId = tab.id;
    g_renameDialog.targetPath = targetPath;
    CopyToFixedBuffer(g_renameDialog.nameBuffer, sizeof(g_renameDialog.nameBuffer), initialName);
}

void RequestDeleteDialog(const ExplorerTab& tab, const std::filesystem::path& targetPath){
    g_deleteDialog.openRequested = true;
    g_deleteDialog.tabId = tab.id;
    g_deleteDialog.targetPath = targetPath;
}

bool CanOperateOnTargetPath(const std::filesystem::path& targetPath){
    std::filesystem::path bundlePath;
    std::string entryPath;
    if(AssetBundleRegistry::DecodeVirtualEntryPath(targetPath, bundlePath, entryPath)){
        return !entryPath.empty();
    }
    return !targetPath.parent_path().empty();
}

bool IsRenameActiveForEntry(const ExplorerTab& tab, const std::filesystem::path& path){
    return g_renameDialog.active && g_renameDialog.tabId == tab.id && SamePath(g_renameDialog.targetPath, path);
}

bool SubmitInlineRename(ExplorerTab& tab, std::string* outError){
    if(!g_renameDialog.active || g_renameDialog.tabId != tab.id){
        return false;
    }
    if(RenamePathFromExplorer(tab, g_renameDialog.targetPath, g_renameDialog.nameBuffer, outError)){
        ClearRenameDialog();
        return true;
    }
    return false;
}

void DrawDeleteModal(ExplorerTab& tab){
    if(g_deleteDialog.tabId != tab.id){
        return;
    }

    if(g_deleteDialog.openRequested){
        ImGui::OpenPopup("Confirm Delete");
        g_deleteDialog.openRequested = false;
    }

    ImGui::PushStyleColor(ImGuiCol_ModalWindowDimBg, ImVec4(0.0f, 0.0f, 0.0f, 0.82f));
    ImGui::SetNextWindowSize(ImVec2(360.0f, 0.0f), ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if(ImGui::BeginPopupModal(
        "Confirm Delete",
        nullptr,
        ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings))
    {
        const std::string label = g_deleteDialog.targetPath.filename().string();
        ImGui::TextWrapped("Delete '%s'?", label.empty() ? g_deleteDialog.targetPath.generic_string().c_str() : label.c_str());
        ImGui::Spacing();

        std::string deleteError;
        if(ImGui::Button("Delete", ImVec2(110.0f, 0.0f))){
            if(!DeletePathFromExplorer(tab, g_deleteDialog.targetPath, &deleteError)){
                if(!deleteError.empty()){
                    tab.status = deleteError;
                }
            }else{
                tab.status.clear();
                AssetBundleRegistry::Instance.scanKnownLocations(nullptr);
            }
            ClearDeleteDialog();
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if(ImGui::Button("Cancel", ImVec2(110.0f, 0.0f))){
            ClearDeleteDialog();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleColor();

    if(!ImGui::IsPopupOpen("Confirm Delete") && !g_deleteDialog.openRequested){
        ClearDeleteDialog();
    }
}

bool DrawBrowserTile(const char* id,
                     const BrowserEntry& entry,
                     float tileSize,
                     bool selected,
                     bool bundleViewActive,
                     bool* outDoubleClicked){
    if(outDoubleClicked){
        *outDoubleClicked = false;
    }

    const ImVec2 cursor = ImGui::GetCursorScreenPos();
    const ImVec2 size(tileSize, tileSize);
    const bool clicked = ImGui::InvisibleButton(id, size);
    const bool hovered = ImGui::IsItemHovered();
    const bool doubleClicked = hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
    if(outDoubleClicked){
        *outDoubleClicked = doubleClicked;
    }

    ImDrawList* drawList = ImGui::GetWindowDrawList();
    const ImU32 frame = selected
        ? IM_COL32(98, 164, 255, 255)
        : (hovered ? IM_COL32(238, 238, 238, 255) : IM_COL32(46, 46, 46, 255));
    const ImU32 cardBackground = bundleViewActive ? IM_COL32(17, 30, 44, 255) : IM_COL32(20, 20, 24, 255);
    drawList->AddRectFilled(cursor, ImVec2(cursor.x + size.x, cursor.y + size.y), cardBackground, 6.0f);
    drawList->AddRect(cursor, ImVec2(cursor.x + size.x, cursor.y + size.y), frame, 6.0f, 0, 2.0f);

    const float inset = 8.0f;
    const ImVec2 innerMin(cursor.x + inset, cursor.y + inset);
    const ImVec2 innerMax(cursor.x + size.x - inset, cursor.y + size.y - inset);
    const float innerWidth = std::max(0.0f, innerMax.x - innerMin.x);
    const float innerHeight = std::max(0.0f, innerMax.y - innerMin.y);
    const float squareSide = std::min(innerWidth, innerHeight);
    const ImVec2 squareMin(
        innerMin.x + ((innerWidth - squareSide) * 0.5f),
        innerMin.y + ((innerHeight - squareSide) * 0.5f)
    );
    const ImVec2 squareMax(squareMin.x + squareSide, squareMin.y + squareSide);

    bool drewPreview = false;
    if(!entry.isDirectory && !entry.isBundleCandidate && !entry.isUp){
        if(ImagePreviewCacheEntry* preview = ResolveImagePreview(entry.path)){
            if(preview->textureId != 0){
                drawList->AddRectFilled(squareMin, squareMax, IM_COL32(20, 20, 20, 255), 4.0f);
                DrawCenteredTextureInSquare(drawList, preview->textureId, preview->width, preview->height, squareMin, squareSide);
                drewPreview = true;
            }
        }
    }

    if(!drewPreview){
        const ImU32 base = BrowserEntryColor(entry, bundleViewActive);
        drawList->AddRectFilled(innerMin, innerMax, base, 4.0f);
        const char* glyph = BrowserEntryGlyph(entry);
        const ImVec2 textSize = ImGui::CalcTextSize(glyph);
        const ImVec2 textPos(
            innerMin.x + ((innerMax.x - innerMin.x - textSize.x) * 0.5f),
            innerMin.y + ((innerMax.y - innerMin.y - textSize.y) * 0.5f)
        );
        drawList->AddText(textPos, IM_COL32(255, 255, 255, 255), glyph);
    }

    return clicked;
}

bool EnterExplorerContainer(ExplorerTab& tab, const BrowserEntry& entry, std::string* outError){
    if(entry.isUp){
        NavigateUp(tab);
        return true;
    }
    if(entry.isDirectory){
        tab.currentDirectory = entry.path;
        tab.selectedPath.clear();
        return true;
    }
    if(entry.isBundleCandidate){
        if(!EnsureBundleMounted(entry.path, outError)){
            return false;
        }
        tab.currentDirectory = AssetBundleRegistry::MakeVirtualEntryPath(entry.path, "", true);
        tab.selectedPath.clear();
        return true;
    }
    return false;
}

void DrawExplorer(ExplorerTab& tab){
    EnsureCurrentDirectoryValid(tab);
    const bool bundleViewActive = AssetBundleRegistry::IsVirtualEntryPath(tab.currentDirectory);
    if(g_renameDialog.active && g_renameDialog.tabId == tab.id && !PathExists(g_renameDialog.targetPath)){
        ClearRenameDialog();
    }

    const std::string pathLabel = AssetDescriptorUtils::AbsolutePathToAssetRef(tab.currentDirectory);
    ImGui::Text("Directory: %s", pathLabel.c_str());

    if(ImGui::Button("Up")){
        NavigateUp(tab);
    }
    ImGui::SameLine();
    if(ImGui::Button("Scan Bundles")){
        std::string scanError;
        const size_t mounted = AssetBundleRegistry::Instance.scanKnownLocations(&scanError);
        if(!scanError.empty()){
            tab.status = scanError;
        }else{
            tab.status = "Mounted " + std::to_string(mounted) + " new bundle(s).";
        }
    }
    ImGui::SameLine();
    ImGui::Checkbox("Show Extensions", &g_showFileExtensions);

    ImGui::Separator();

    std::vector<BrowserEntry> entries;
    std::string listError;
    CollectBrowserEntries(tab, entries, &listError);
    if(!listError.empty()){
        tab.status = listError;
    }

    if(bundleViewActive){
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.075f, 0.095f, 0.135f, 1.0f));
    }
    ImGui::BeginChild("ExplorerEntries", ImVec2(0.0f, -48.0f), true);
    bool anyEntryHovered = false;
    if(entries.empty()){
        ImGui::TextDisabled("Directory empty.");
    }else{
        const float tileSize = 92.0f;
        const float tileGap = 10.0f;
        const float cellWidth = tileSize + (tileGap * 2.0f);
        const int columns = std::max(1, static_cast<int>(ImGui::GetContentRegionAvail().x / cellWidth));
        ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(tileGap, tileGap));
        if(ImGui::BeginTable(
            "ExplorerTiles",
            columns,
            ImGuiTableFlags_SizingFixedFit
        )){
            for(size_t i = 0; i < entries.size(); ++i){
                const BrowserEntry& entry = entries[i];
                ImGui::TableNextColumn();
                ImGui::PushID(static_cast<int>(i));

                const bool selected = SamePath(tab.selectedPath, entry.path);
                bool doubleClicked = false;
                bool clicked = DrawBrowserTile("ExplorerTile", entry, tileSize, selected, bundleViewActive, &doubleClicked);
                const ImVec2 tileMin = ImGui::GetItemRectMin();
                const ImVec2 tileMax = ImGui::GetItemRectMax();
                const bool tileHovered = ImGui::IsMouseHoveringRect(tileMin, tileMax, false);
                const bool tileRightClicked = tileHovered && ImGui::IsMouseReleased(ImGuiMouseButton_Right);

                bool labelHovered = false;
                bool labelClicked = false;
                bool labelDoubleClicked = false;
                bool labelRightClicked = false;
                const bool renamingEntry = IsRenameActiveForEntry(tab, entry.path);
                if(renamingEntry){
                    ImGui::SetNextItemWidth(tileSize);
                    if(g_renameDialog.focusInput){
                        ImGui::SetKeyboardFocusHere();
                        g_renameDialog.focusInput = false;
                    }
                    const bool submittedByEnter = ImGui::InputText(
                        "##RenameInline",
                        g_renameDialog.nameBuffer,
                        sizeof(g_renameDialog.nameBuffer),
                        ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll
                    );
                    labelHovered = ImGui::IsItemHovered();
                    const bool inputActive = ImGui::IsItemActive();
                    const bool lostFocus = ImGui::IsItemDeactivated();
                    anyEntryHovered = true;

                    std::string renameError;
                    if(inputActive && ImGui::IsKeyPressed(ImGuiKey_Escape, false)){
                        ClearRenameDialog();
                    }else if(submittedByEnter || lostFocus){
                        if(SubmitInlineRename(tab, &renameError)){
                            tab.status.clear();
                        }else if(!renameError.empty()){
                            tab.status = renameError;
                            g_renameDialog.focusInput = true;
                        }
                    }
                }else{
                    const std::string displayLabel = TruncateLabelToWidth(BuildEntryDisplayLabel(entry), tileSize);
                    const float labelWidth = ImGui::CalcTextSize(displayLabel.c_str()).x;
                    if(labelWidth < tileSize){
                        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ((tileSize - labelWidth) * 0.5f));
                    }
                    ImGui::TextUnformatted(displayLabel.c_str());
                    labelHovered = ImGui::IsItemHovered();
                    labelClicked = labelHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
                    labelDoubleClicked = labelHovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
                    labelRightClicked = labelHovered && ImGui::IsMouseReleased(ImGuiMouseButton_Right);
                }

                anyEntryHovered = anyEntryHovered || tileHovered || labelHovered;
                if(renamingEntry){
                    clicked = false;
                    doubleClicked = false;
                }
                clicked = clicked || labelClicked;
                doubleClicked = doubleClicked || labelDoubleClicked;

                if(!renamingEntry && (tileRightClicked || labelRightClicked)){
                    if(!selected){
                        tab.selectedPath = entry.path;
                    }
                    ImGui::OpenPopup("EntryContext");
                    clicked = false;
                    doubleClicked = false;
                }

                if(clicked && !selected){
                    tab.selectedPath = entry.path;
                }

                if(doubleClicked && (entry.isUp || entry.opensContainer)){
                    std::string openError;
                    if(!EnterExplorerContainer(tab, entry, &openError)){
                        if(!openError.empty()){
                            tab.status = openError;
                        }
                    }else{
                        tab.status.clear();
                    }
                }

                if(ImGui::BeginPopup("EntryContext")){
                    DrawExplorerContextMenu(tab, entry.path, true);
                    ImGui::EndPopup();
                }

                ImGui::PopID();
            }
            ImGui::EndTable();
        }
        ImGui::PopStyleVar();
    }

    if(ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByPopup) &&
       ImGui::IsMouseReleased(ImGuiMouseButton_Left) &&
       !anyEntryHovered){
        tab.selectedPath.clear();
    }

    if(ImGui::BeginPopupContextWindow("BackgroundContext", ImGuiPopupFlags_MouseButtonRight | ImGuiPopupFlags_NoOpenOverItems)){
        DrawExplorerContextMenu(tab, std::filesystem::path(), false);
        ImGui::EndPopup();
    }

    const bool shortcutsAllowed =
        ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) &&
        !ImGui::IsAnyItemActive() &&
        !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId);
    const bool renameActiveInTab = g_renameDialog.active && g_renameDialog.tabId == tab.id;
    const bool ctrlHeld = ImGui::GetIO().KeyCtrl;
    bool selectedExists = false;
    bool selectedIsDirectory = false;
    if(!tab.selectedPath.empty()){
        selectedExists = PathExists(tab.selectedPath, &selectedIsDirectory);
    }
    const bool selectedCanOperate = selectedExists && CanOperateOnTargetPath(tab.selectedPath);
    const bool selectedIsBundle = selectedExists && ExplorerPathUtils::IsBundleCandidatePath(tab.selectedPath);

    if(shortcutsAllowed && !renameActiveInTab){
        if(selectedCanOperate && ImGui::IsKeyPressed(ImGuiKey_F2, false)){
            RequestRenameDialog(tab, tab.selectedPath);
        }
        if(selectedCanOperate && ImGui::IsKeyPressed(ImGuiKey_Delete, false)){
            RequestDeleteDialog(tab, tab.selectedPath);
        }
        if(selectedCanOperate && ctrlHeld && ImGui::IsKeyPressed(ImGuiKey_C, false)){
            g_clipboard.path = tab.selectedPath;
            g_clipboard.cutMode = false;
            g_clipboard.hasData = true;
            tab.status.clear();
        }
        if(selectedCanOperate && ctrlHeld && ImGui::IsKeyPressed(ImGuiKey_X, false)){
            g_clipboard.path = tab.selectedPath;
            g_clipboard.cutMode = true;
            g_clipboard.hasData = true;
            tab.status.clear();
        }
        if(ctrlHeld && ImGui::IsKeyPressed(ImGuiKey_V, false)){
            std::string pasteError;
            if(!PasteClipboard(tab, &pasteError)){
                tab.status = pasteError;
            }else{
                tab.status.clear();
            }
        }
        if(ImGui::IsKeyPressed(ImGuiKey_Backspace, false)){
            NavigateUp(tab);
            tab.status.clear();
        }
        if(selectedExists && ImGui::IsKeyPressed(ImGuiKey_Enter, false) && (selectedIsDirectory || selectedIsBundle)){
            std::string openError;
            if(!OpenTarget(tab, tab.selectedPath, &openError)){
                tab.status = openError;
            }else{
                tab.status.clear();
            }
        }
    }

    ImGui::EndChild();
    if(bundleViewActive){
        ImGui::PopStyleColor();
    }

    DrawDeleteModal(tab);

    if(g_clipboard.hasData){
        ImGui::TextDisabled(
            "Clipboard: %s %s",
            g_clipboard.cutMode ? "Cut" : "Copy",
            AssetDescriptorUtils::AbsolutePathToAssetRef(g_clipboard.path).c_str()
        );
    }else{
        ImGui::TextDisabled("Clipboard: <empty>");
    }

    if(!tab.status.empty()){
        ImGui::TextWrapped("%s", tab.status.c_str());
    }
}

ExplorerTab CreateTab(const std::filesystem::path& initialDirectory){
    ExplorerTab tab;
    tab.id = g_nextTabId++;
    tab.title = "View " + std::to_string(tab.id);
    tab.currentDirectory = initialDirectory.empty() ? std::filesystem::path(File::GetCWD()) : NormalizePath(initialDirectory);
    tab.selectedPath.clear();
    tab.status.clear();
    return tab;
}

ExplorerTab* FindActiveTab(){
    for(auto& tab : g_tabs){
        if(tab.id == g_activeTabId){
            return &tab;
        }
    }
    if(!g_tabs.empty()){
        g_activeTabId = g_tabs.front().id;
        return &g_tabs.front();
    }
    return nullptr;
}

} // namespace

int main(int argc, char** argv){
    (void)argc;
    (void)argv;

    if(!SDL_Init(SDL_INIT_VIDEO)){
        return 1;
    }

    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);

    SDL_Window* window = SDL_CreateWindow("GrabRabbit Demo", 1440, 860, SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE);
    if(!window){
        SDL_Quit();
        return 1;
    }

    SDL_GLContext glContext = SDL_GL_CreateContext(window);
    if(!glContext){
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }

    if(!gladLoadGLLoader((GLADloadproc)SDL_GL_GetProcAddress)){
        SDL_GL_DestroyContext(glContext);
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }

    SDL_GL_SetSwapInterval(1);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    ImGui::StyleColorsDark();

    ImGui_ImplSDL3_InitForOpenGL(window, glContext);
    ImGui_ImplOpenGL3_Init("#version 130");

    std::string scanError;
    AssetBundleRegistry::Instance.scanKnownLocations(&scanError);

    g_tabs.push_back(CreateTab(std::filesystem::path(File::GetCWD())));
    g_activeTabId = g_tabs.front().id;

    bool running = true;
    while(running){
        SDL_Event event;
        while(SDL_PollEvent(&event)){
            ImGui_ImplSDL3_ProcessEvent(&event);
            if(event.type == SDL_EVENT_QUIT){
                running = false;
            }
        }

        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();

        ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f), ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize, ImGuiCond_Always);
        ImGui::Begin(
            "GrabRabbitExplorerRoot",
            nullptr,
            ImGuiWindowFlags_NoDecoration |
                ImGuiWindowFlags_NoMove |
                ImGuiWindowFlags_NoSavedSettings
        );

        ExplorerTab* activeTab = FindActiveTab();

        ImGui::BeginChild("QuickPanel", ImVec2(290.0f, 0.0f), true);
        if(activeTab){
            DrawQuickPanel(*activeTab);
        }else{
            ImGui::TextDisabled("No active tab.");
        }
        ImGui::EndChild();

        ImGui::SameLine();

        ImGui::BeginChild("TabbedExplorer", ImVec2(0.0f, 0.0f), false);
        enum class PendingTabAction {
            None,
            Current,
            Others,
            Left,
            Right,
            All
        };

        auto hasTabId = [](int tabId) -> bool{
            if(tabId < 0){
                return false;
            }
            for(const auto& tab : g_tabs){
                if(tab.id == tabId){
                    return true;
                }
            }
            return false;
        };
        auto ensureTabStateValid = [&](){
            if(g_tabs.empty()){
                g_tabs.push_back(CreateTab(std::filesystem::path(File::GetCWD())));
            }
            if(!hasTabId(g_activeTabId)){
                g_activeTabId = g_tabs.front().id;
            }
            if(!hasTabId(g_renameDialog.tabId)){
                ClearRenameDialog();
            }
            if(!hasTabId(g_deleteDialog.tabId)){
                ClearDeleteDialog();
            }
        };
        auto findTabIndex = [](int tabId) -> int{
            for(size_t i = 0; i < g_tabs.size(); ++i){
                if(g_tabs[i].id == tabId){
                    return static_cast<int>(i);
                }
            }
            return -1;
        };
        auto addNewTab = [&](){
            std::filesystem::path seedPath = std::filesystem::path(File::GetCWD());
            if(activeTab){
                seedPath = activeTab->currentDirectory;
                if(AssetBundleRegistry::IsVirtualEntryPath(seedPath)){
                    std::filesystem::path bundlePath;
                    std::string entryPath;
                    if(AssetBundleRegistry::DecodeVirtualEntryPath(seedPath, bundlePath, entryPath)){
                        seedPath = bundlePath.parent_path();
                    }
                }
            }
            g_tabs.push_back(CreateTab(seedPath));
            g_activeTabId = g_tabs.back().id;
        };
        auto applyTabAction = [&](PendingTabAction action, int tabId){
            if(action == PendingTabAction::None){
                return;
            }

            const int targetIndex = findTabIndex(tabId);
            if(action != PendingTabAction::All && targetIndex < 0){
                return;
            }

            switch(action){
                case PendingTabAction::Current:
                    g_tabs.erase(g_tabs.begin() + targetIndex);
                    break;
                case PendingTabAction::Others:
                    g_tabs = {g_tabs[targetIndex]};
                    break;
                case PendingTabAction::Left:
                    g_tabs.erase(g_tabs.begin(), g_tabs.begin() + targetIndex);
                    break;
                case PendingTabAction::Right:
                    g_tabs.erase(g_tabs.begin() + targetIndex + 1, g_tabs.end());
                    break;
                case PendingTabAction::All:
                    g_tabs.clear();
                    break;
                case PendingTabAction::None:
                default:
                    break;
            }

            ensureTabStateValid();
        };

        PendingTabAction pendingTabAction = PendingTabAction::None;
        int pendingTabActionId = -1;
        int closeTabId = -1;
        const bool tabShortcutsAllowed =
            ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) &&
            !ImGui::IsAnyItemActive() &&
            !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId);
        if(tabShortcutsAllowed && ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_N, false)){
            addNewTab();
        }

        if(ImGui::BeginTabBar("ExplorerTabs", ImGuiTabBarFlags_Reorderable | ImGuiTabBarFlags_AutoSelectNewTabs)){
            for(auto& tab : g_tabs){
                bool open = true;
                const bool tabOpen = ImGui::BeginTabItem(tab.title.c_str(), &open);
                if(ImGui::BeginPopupContextItem("TabContext")){
                    const bool canCloseMany = g_tabs.size() > 1;
                    if(ImGui::MenuItem("Close")){
                        pendingTabAction = PendingTabAction::Current;
                        pendingTabActionId = tab.id;
                    }
                    if(ImGui::MenuItem("Close Others", nullptr, false, canCloseMany)){
                        pendingTabAction = PendingTabAction::Others;
                        pendingTabActionId = tab.id;
                    }
                    if(ImGui::MenuItem("Close All To Left", nullptr, false, canCloseMany)){
                        pendingTabAction = PendingTabAction::Left;
                        pendingTabActionId = tab.id;
                    }
                    if(ImGui::MenuItem("Close All To Right", nullptr, false, canCloseMany)){
                        pendingTabAction = PendingTabAction::Right;
                        pendingTabActionId = tab.id;
                    }
                    if(ImGui::MenuItem("Close All", nullptr, false, canCloseMany)){
                        pendingTabAction = PendingTabAction::All;
                        pendingTabActionId = tab.id;
                    }
                    ImGui::EndPopup();
                }

                if(tabOpen){
                    g_activeTabId = tab.id;
                    DrawExplorer(tab);
                    ImGui::EndTabItem();
                }
                if(!open){
                    closeTabId = tab.id;
                }
            }

            if(ImGui::TabItemButton("+", ImGuiTabItemFlags_Trailing)){
                addNewTab();
            }

            ImGui::EndTabBar();
        }

        if(closeTabId >= 0){
            pendingTabAction = PendingTabAction::Current;
            pendingTabActionId = closeTabId;
        }
        if(pendingTabAction != PendingTabAction::None){
            applyTabAction(pendingTabAction, pendingTabActionId);
        }

        ImGui::EndChild();
        ImGui::End();

        ImGui::Render();
        glViewport(0, 0, static_cast<int>(io.DisplaySize.x), static_cast<int>(io.DisplaySize.y));
        glClearColor(0.09f, 0.10f, 0.13f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        SDL_GL_SwapWindow(window);
    }

    ClearImagePreviewCache();
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();

    SDL_GL_DestroyContext(glContext);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
