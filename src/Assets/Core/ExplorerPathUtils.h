/**
 * @file src/Assets/Core/ExplorerPathUtils.h
 * @brief Shared utility helpers for file explorer style workflows.
 */

#ifndef EXPLORER_PATH_UTILS_H
#define EXPLORER_PATH_UTILS_H

#include "Assets/Bundles/AssetBundle.h"
#include "Assets/Bundles/AssetBundleRegistry.h"
#include "Assets/Core/AssetDescriptorUtils.h"
#include "Foundation/Util/StringUtils.h"

#include <array>
#include <filesystem>
#include <string>

namespace ExplorerPathUtils {

inline bool PathExists(const std::filesystem::path& path, bool* outIsDirectory = nullptr){
    return AssetDescriptorUtils::PathExists(path, outIsDirectory);
}

inline std::string NormalizePathKey(const std::filesystem::path& path){
    if(AssetBundleRegistry::IsVirtualEntryPath(path)){
        std::string key = path.lexically_normal().generic_string();
        #ifdef _WIN32
            key = StringUtils::ToLowerCase(key);
        #endif
        return key;
    }

    std::error_code ec;
    std::filesystem::path normalized = std::filesystem::weakly_canonical(path, ec);
    if(ec){
        normalized = path.lexically_normal();
    }

    std::string key = normalized.generic_string();
    #ifdef _WIN32
        key = StringUtils::ToLowerCase(key);
    #endif
    return key;
}

inline bool SamePath(const std::filesystem::path& a, const std::filesystem::path& b){
    return NormalizePathKey(a) == NormalizePathKey(b);
}

inline std::filesystem::path NormalizePath(const std::filesystem::path& path){
    if(AssetBundleRegistry::IsVirtualEntryPath(path)){
        return path.lexically_normal();
    }

    std::error_code ec;
    std::filesystem::path normalized = std::filesystem::weakly_canonical(path, ec);
    if(ec){
        normalized = path.lexically_normal();
    }
    return normalized;
}

inline std::filesystem::path MakeUniqueSiblingPath(const std::filesystem::path& desiredPath){
    if(!PathExists(desiredPath)){
        return desiredPath;
    }

    const std::filesystem::path parent = desiredPath.parent_path();
    std::string stem = desiredPath.stem().string();
    std::string ext = desiredPath.extension().string();
    if(stem.empty()){
        stem = desiredPath.filename().string();
        ext.clear();
    }

    int suffix = 1;
    while(true){
        const std::filesystem::path candidate = parent / (stem + "_" + std::to_string(suffix) + ext);
        if(!PathExists(candidate)){
            return candidate;
        }
        ++suffix;
    }
}

inline std::filesystem::path MakeUniquePathWithSuffix(const std::filesystem::path& desiredPath, const std::string& suffix){
    const std::filesystem::path parent = desiredPath.parent_path();
    std::string base = desiredPath.filename().string();
    const std::string suffixLower = StringUtils::ToLowerCase(suffix);
    const std::string baseLower = StringUtils::ToLowerCase(base);
    if(!StringUtils::EndsWith(baseLower, suffixLower)){
        base += suffix;
    }

    std::string prefix = base;
    if(StringUtils::EndsWith(StringUtils::ToLowerCase(prefix), suffixLower) && prefix.size() > suffix.size()){
        prefix = prefix.substr(0, prefix.size() - suffix.size());
    }

    std::filesystem::path candidate = parent / (prefix + suffix);
    if(!PathExists(candidate)){
        return candidate;
    }

    int index = 1;
    while(true){
        candidate = parent / (prefix + "_" + std::to_string(index) + suffix);
        if(!PathExists(candidate)){
            return candidate;
        }
        ++index;
    }
}

inline bool IsBundleCandidatePath(const std::filesystem::path& path){
    return !AssetBundleRegistry::IsVirtualEntryPath(path) && AssetBundle::IsBundlePath(path);
}

inline bool IsImagePreviewCandidate(const std::filesystem::path& path){
    const std::string ext = StringUtils::ToLowerCase(path.extension().string());
    static const std::array<const char*, 10> imageExtensions = {
        ".png",
        ".jpg",
        ".jpeg",
        ".bmp",
        ".tga",
        ".gif",
        ".ppm",
        ".pgm",
        ".hdr",
        ".pic"
    };

    for(const char* candidate : imageExtensions){
        if(ext == candidate){
            return true;
        }
    }
    return false;
}

} // namespace ExplorerPathUtils

#endif // EXPLORER_PATH_UTILS_H

