/**
 * @file src/test/LibraryTests.cpp
 * @brief Automated tests for GrabRabbit core behavior.
 */

#include <chrono>
#include <filesystem>
#include <functional>
#include <iostream>
#include <string>
#include <vector>

#include "Assets/Bundles/AssetBundle.h"
#include "Assets/Bundles/AssetBundleRegistry.h"
#include "Assets/Core/Asset.h"
#include "Foundation/Compression/CompressedFile.h"
#include "Foundation/IO/File.h"
#include "Serialization/Schema/ManifestSchemas.h"

namespace {

struct TestCase {
    const char* name = "";
    std::function<bool(std::string&)> run;
};

std::filesystem::path MakeUniqueTestRoot(const std::string& label){
    const auto now = std::chrono::high_resolution_clock::now().time_since_epoch().count();
    std::filesystem::path root =
        std::filesystem::temp_directory_path() /
        ("GrabRabbitTests_" + label + "_" + std::to_string(now));
    std::error_code ec;
    std::filesystem::create_directories(root, ec);
    return root;
}

void CleanupDirectory(const std::filesystem::path& root){
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
}

bool Expect(bool condition, const std::string& message, std::string& outError){
    if(condition){
        return true;
    }
    outError = message;
    return false;
}

bool WriteTextFile(const std::filesystem::path& path, const std::string& text, std::string& outError){
    const std::filesystem::path parent = path.parent_path();
    std::error_code ec;
    if(!parent.empty()){
        std::filesystem::create_directories(parent, ec);
    }

    auto writer = std::make_unique<FileWriter>(new File(path.string()));
    writer->put(text.c_str());
    if(!writer->flush()){
        outError = "Failed writing file: " + path.generic_string();
        writer->close();
        return false;
    }
    writer->close();
    return true;
}

bool TestFileRoundTrip(std::string& outError){
    const std::filesystem::path root = MakeUniqueTestRoot("file");
    const std::filesystem::path filePath = root / "roundtrip.txt";

    if(!WriteTextFile(filePath, "grab-rabbit-file-test", outError)){
        CleanupDirectory(root);
        return false;
    }

    File file(filePath.string());
    FileBlob blob = FileReader::Read(&file);
    const bool ok = Expect(blob.asString() == "grab-rabbit-file-test", "FileReader/FileWriter round trip mismatch.", outError);
    CleanupDirectory(root);
    return ok;
}

bool TestCompressedArchiveRoundTrip(std::string& outError){
    const std::filesystem::path root = MakeUniqueTestRoot("compressed");
    const std::filesystem::path archivePath = root / "archive.zip";

    std::vector<CompressedFile::WriteEntry> entries;
    CompressedFile::WriteEntry dirEntry;
    dirEntry.path = "payload/";
    dirEntry.isDirectory = true;
    entries.push_back(dirEntry);

    CompressedFile::WriteEntry fileEntry;
    fileEntry.path = "payload/hello.txt";
    fileEntry.data = BinaryBuffer{'h', 'e', 'l', 'l', 'o'};
    fileEntry.isDirectory = false;
    fileEntry.preferCompression = true;
    entries.push_back(fileEntry);

    CompressedFile archive;
    if(!archive.writeToPath(archivePath, entries, &outError)){
        CleanupDirectory(root);
        return false;
    }

    CompressedFile opened;
    if(!opened.open(archivePath, &outError)){
        CleanupDirectory(root);
        return false;
    }

    BinaryBuffer readData;
    if(!opened.readEntry("payload/hello.txt", readData, &outError)){
        CleanupDirectory(root);
        return false;
    }

    const bool ok =
        Expect(std::string(readData.begin(), readData.end()) == "hello", "CompressedFile read data mismatch.", outError) &&
        Expect(opened.hasEntry("payload/hello.txt"), "CompressedFile missing expected entry.", outError);
    CleanupDirectory(root);
    return ok;
}

bool TestAssetAliasResolution(std::string& outError){
    const std::filesystem::path root = MakeUniqueTestRoot("alias");
    const std::filesystem::path shaderPath = root / "res" / "shaders" / "lit.vert";

    if(!WriteTextFile(shaderPath, "void main(){}", outError)){
        CleanupDirectory(root);
        return false;
    }

    AssetManager manager;
    manager.assignAlias("@root", root.generic_string());
    manager.assignAlias("@res", "@root/res");
    manager.assignAlias("@shaders", "@res/shaders");

    std::filesystem::path resolvedPath;
    if(!manager.tryResolveAbsolutePath("@shaders/lit.vert", resolvedPath, &outError)){
        CleanupDirectory(root);
        return false;
    }

    if(!Expect(std::filesystem::exists(resolvedPath), "Resolved alias path does not exist.", outError)){
        CleanupDirectory(root);
        return false;
    }

    auto asset = manager.getOrLoad("@shaders/lit.vert");
    const bool ok = Expect(static_cast<bool>(asset), "AssetManager failed to load aliased file.", outError) &&
                    Expect(asset->asString() == "void main(){}", "Loaded aliased asset content mismatch.", outError);
    CleanupDirectory(root);
    return ok;
}

bool TestCircularAliasProtection(std::string& outError){
    AssetManager manager;
    manager.assignAlias("@a", "@b");
    manager.assignAlias("@b", "@a");

    std::filesystem::path resolvedPath;
    std::string error;
    const bool resolved = manager.tryResolveAbsolutePath("@a/file.txt", resolvedPath, &error);
    return Expect(!resolved && error.find("Circular alias") != std::string::npos,
                  "Circular alias was not detected.",
                  outError);
}

bool TestAssetManifestSchemaRoundTrip(std::string& outError){
    JsonSchema::AssetManifestSchema manifest;
    manifest.bundleAlias = "demo_bundle";
    manifest.rootEntry = "folder/hello.txt";

    JsonSchema::AssetManifestSchema::Entry dir;
    dir.path = "folder/";
    dir.kind = "directory";
    manifest.entries.push_back(dir);

    JsonSchema::AssetManifestSchema::Entry file;
    file.path = "folder/hello.txt";
    file.kind = "file";
    file.size = 5;
    file.hash = "crc32:3610A686";
    file.sourceRef = "@root/hello.txt";
    manifest.entries.push_back(file);

    std::string json;
    if(!manifest.WriteToString(json, &outError, true)){
        return false;
    }

    JsonSchema::AssetManifestSchema loaded;
    if(!loaded.LoadFromText(json, &outError)){
        return false;
    }

    return Expect(loaded.bundleAlias == "demo_bundle", "Manifest bundleAlias mismatch.", outError) &&
           Expect(loaded.rootEntry == "folder/hello.txt", "Manifest rootEntry mismatch.", outError) &&
           Expect(loaded.entries.size() == 2, "Manifest entry count mismatch.", outError);
}

bool TestAssetBundleLifecycle(std::string& outError){
    const std::filesystem::path root = MakeUniqueTestRoot("bundle");
    const std::filesystem::path bundlePath = root / "packs" / "sample.bundle.asset";

    AssetBundle bundle;
    if(!bundle.createEmpty(bundlePath, "sample", &outError)){
        CleanupDirectory(root);
        return false;
    }

    BinaryBuffer bytes{'h', 'i'};
    if(!bundle.ensureDirectory("folder", &outError) ||
       !bundle.addOrUpdateFileFromBuffer("folder/hello.txt", bytes, "@root/hello.txt", &outError) ||
       !bundle.save(&outError)){
        CleanupDirectory(root);
        return false;
    }

    AssetBundle opened;
    if(!opened.open(bundlePath, &outError)){
        CleanupDirectory(root);
        return false;
    }

    std::string text;
    if(!opened.readEntryText("folder/hello.txt", text, &outError)){
        CleanupDirectory(root);
        return false;
    }

    if(!Expect(text == "hi", "Bundle entry text mismatch.", outError)){
        CleanupDirectory(root);
        return false;
    }

    if(!opened.renameEntry("folder/hello.txt", "folder/renamed.txt", &outError) ||
       !opened.save(&outError)){
        CleanupDirectory(root);
        return false;
    }

    AssetBundle reopened;
    if(!reopened.open(bundlePath, &outError)){
        CleanupDirectory(root);
        return false;
    }

    if(!reopened.readEntryText("folder/renamed.txt", text, &outError)){
        CleanupDirectory(root);
        return false;
    }

    const bool ok = Expect(text == "hi", "Renamed bundle entry text mismatch.", outError);
    CleanupDirectory(root);
    return ok;
}

bool TestBundleRegistryAliasDirectoryScan(std::string& outError){
    const std::filesystem::path root = MakeUniqueTestRoot("registry");
    const std::filesystem::path nestedDir = root / "nested" / "assets";
    const std::filesystem::path bundlePath = nestedDir / "scan.bundle.asset";

    std::error_code ec;
    std::filesystem::create_directories(nestedDir, ec);

    AssetBundle created;
    if(!created.createEmpty(bundlePath, "scan", &outError)){
        CleanupDirectory(root);
        return false;
    }

    AssetManager::Instance.assignAlias("@scanroot", root.generic_string());
    AssetBundleRegistry registry;

    const size_t firstMountCount = registry.scanKnownLocations(&outError);
    if(!Expect(firstMountCount >= 1, "Expected at least one mounted bundle during scan.", outError)){
        registry.clear();
        AssetManager::Instance.unassignAlias("@scanroot");
        CleanupDirectory(root);
        return false;
    }

    if(!Expect(static_cast<bool>(registry.getBundleByPath(bundlePath)), "Scanned bundle is not mounted by path.", outError)){
        registry.clear();
        AssetManager::Instance.unassignAlias("@scanroot");
        CleanupDirectory(root);
        return false;
    }

    std::string secondError;
    const size_t secondMountCount = registry.scanKnownLocations(&secondError);
    const bool ok = Expect(secondMountCount == 0, "Incremental scan should mount zero new bundles when unchanged.", outError);

    registry.clear();
    AssetManager::Instance.unassignAlias("@scanroot");
    CleanupDirectory(root);
    return ok;
}

bool TestBundleExtensionVariants(std::string& outError){
    if(!Expect(AssetBundle::IsBundlePath("sample.bundle"), "Expected .bundle extension to be recognized.", outError) ||
       !Expect(AssetBundle::IsBundlePath("sample.asset.bundle"), "Expected .asset.bundle extension to be recognized.", outError) ||
       !Expect(AssetBundle::IsBundlePath("sample.bundle.asset"), "Expected .bundle.asset extension to be recognized.", outError) ||
       !Expect(!AssetBundle::IsBundlePath("sample.bundle.tmp"), "Unexpected bundle extension match.", outError))
    {
        return false;
    }

    const std::filesystem::path root = MakeUniqueTestRoot("bundle_extensions");
    const std::vector<std::filesystem::path> bundlePaths = {
        root / "variant_a.bundle",
        root / "variant_b.asset.bundle",
        root / "variant_c.bundle.asset"
    };

    for(size_t i = 0; i < bundlePaths.size(); ++i){
        AssetBundle created;
        if(!created.createEmpty(bundlePaths[i], "variant_" + std::to_string(i), &outError)){
            CleanupDirectory(root);
            return false;
        }

        AssetBundle reopened;
        if(!reopened.open(bundlePaths[i], &outError)){
            CleanupDirectory(root);
            return false;
        }
    }

    CleanupDirectory(root);
    return true;
}

} // namespace

int main(){
    const std::vector<TestCase> tests = {
        {"FileRoundTrip", TestFileRoundTrip},
        {"CompressedArchiveRoundTrip", TestCompressedArchiveRoundTrip},
        {"AssetAliasResolution", TestAssetAliasResolution},
        {"CircularAliasProtection", TestCircularAliasProtection},
        {"AssetManifestSchemaRoundTrip", TestAssetManifestSchemaRoundTrip},
        {"AssetBundleLifecycle", TestAssetBundleLifecycle},
        {"BundleRegistryAliasDirectoryScan", TestBundleRegistryAliasDirectoryScan},
        {"BundleExtensionVariants", TestBundleExtensionVariants}
    };

    int failures = 0;
    for(const auto& test : tests){
        std::string error;
        const bool passed = test.run(error);
        if(passed){
            std::cout << "[PASS] " << test.name << std::endl;
        }else{
            std::cout << "[FAIL] " << test.name;
            if(!error.empty()){
                std::cout << " :: " << error;
            }
            std::cout << std::endl;
            ++failures;
        }
    }

    if(failures > 0){
        std::cout << failures << " test(s) failed." << std::endl;
        return 1;
    }

    std::cout << "All tests passed." << std::endl;
    return 0;
}
