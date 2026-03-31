/**
 * @file src/Serialization/Schema/ManifestSchemas.cpp
 * @brief Implementation for ManifestSchemas.
 */

#include "Serialization/Schema/ManifestSchemas.h"

#include <set>

namespace {

void SetManifestError(std::string* outError, const std::string& message){
    if(outError){
        *outError = message;
    }
}

void PrefixManifestError(std::string* outError, const std::string& prefix){
    if(outError && !outError->empty()){
        *outError = prefix + *outError;
    }
}

std::string FieldName(const char* key){
    return key ? std::string(key) : std::string("<null>");
}

bool ValidateManifestKind(const std::string& kind, const std::set<std::string>& allowed, std::string* outError, const std::string& label){
    if(allowed.find(kind) != allowed.end()){
        return true;
    }

    std::string list;
    for(std::set<std::string>::const_iterator it = allowed.begin(); it != allowed.end(); ++it){
        if(!list.empty()){
            list += ", ";
        }
        list += "'";
        list += *it;
        list += "'";
    }

    SetManifestError(outError, label + " has unsupported kind '" + kind + "'. Allowed: " + list + ".");
    return false;
}

} // namespace

namespace JsonSchema {

bool ManifestSchemaBase::DeserializePayload(JsonUtils::JsonVal* payload, int version, std::string* outError){
    ResetManifestState();

    // Payload-level version mirror is optional when reading, but if present it must agree
    // with the canonical top-level schema version.
    if(JsonUtils::ObjHasKey(payload, "manifestVersion")){
        int payloadVersion = 0;
        if(!JsonUtils::TryGetInt(payload, "manifestVersion", payloadVersion)){
            SetManifestError(outError, "Field 'manifestVersion' must be an integer when present.");
            return false;
        }
        if(payloadVersion != version){
            SetManifestError(
                outError,
                "Payload 'manifestVersion' (" + std::to_string(payloadVersion) +
                ") does not match document version (" + std::to_string(version) + ")."
            );
            return false;
        }
    }

    return DeserializeManifestPayload(payload, version, outError);
}

bool ManifestSchemaBase::SerializePayload(yyjson_mut_doc* doc, JsonUtils::JsonMutVal* payload, int version, std::string* outError) const{
    if(!JsonUtils::MutObjAddInt(doc, payload, "manifestVersion", version)){
        SetManifestError(outError, "Failed to write 'manifestVersion' field.");
        return false;
    }
    return SerializeManifestPayload(doc, payload, version, outError);
}

bool ManifestSchemaBase::RequireStringField(JsonUtils::JsonVal* obj, const char* key, std::string& outValue, std::string* outError) const{
    if(JsonUtils::TryGetString(obj, key, outValue)){
        return true;
    }
    SetManifestError(outError, "Missing required string field '" + FieldName(key) + "'.");
    return false;
}

bool ManifestSchemaBase::RequireBoolField(JsonUtils::JsonVal* obj, const char* key, bool& outValue, std::string* outError) const{
    if(JsonUtils::TryGetBool(obj, key, outValue)){
        return true;
    }
    SetManifestError(outError, "Missing required bool field '" + FieldName(key) + "'.");
    return false;
}

bool ManifestSchemaBase::RequireIntField(JsonUtils::JsonVal* obj, const char* key, int& outValue, std::string* outError) const{
    if(JsonUtils::TryGetInt(obj, key, outValue)){
        return true;
    }
    SetManifestError(outError, "Missing required integer field '" + FieldName(key) + "'.");
    return false;
}

bool ManifestSchemaBase::RequireUInt64Field(JsonUtils::JsonVal* obj, const char* key, std::uint64_t& outValue, std::string* outError) const{
    if(JsonUtils::TryGetUInt64(obj, key, outValue)){
        return true;
    }
    SetManifestError(outError, "Missing required unsigned integer field '" + FieldName(key) + "'.");
    return false;
}

bool ManifestSchemaBase::RequireObjectField(JsonUtils::JsonVal* obj, const char* key, JsonUtils::JsonVal*& outValue, std::string* outError) const{
    outValue = JsonUtils::ObjGetObject(obj, key);
    if(outValue){
        return true;
    }
    SetManifestError(outError, "Missing required object field '" + FieldName(key) + "'.");
    return false;
}

bool ManifestSchemaBase::RequireArrayField(JsonUtils::JsonVal* obj, const char* key, JsonUtils::JsonVal*& outValue, std::string* outError) const{
    outValue = JsonUtils::ObjGetArray(obj, key);
    if(outValue){
        return true;
    }
    SetManifestError(outError, "Missing required array field '" + FieldName(key) + "'.");
    return false;
}

bool ManifestSchemaBase::ReadOptionalStringField(JsonUtils::JsonVal* obj, const char* key, std::string& outValue, std::string* outError) const{
    if(!JsonUtils::ObjHasKey(obj, key)){
        return true;
    }
    if(JsonUtils::TryGetString(obj, key, outValue)){
        return true;
    }
    SetManifestError(outError, "Field '" + FieldName(key) + "' must be a string.");
    return false;
}

bool ManifestSchemaBase::ReadOptionalBoolField(JsonUtils::JsonVal* obj, const char* key, bool& outValue, std::string* outError) const{
    if(!JsonUtils::ObjHasKey(obj, key)){
        return true;
    }
    if(JsonUtils::TryGetBool(obj, key, outValue)){
        return true;
    }
    SetManifestError(outError, "Field '" + FieldName(key) + "' must be a bool.");
    return false;
}

bool ManifestSchemaBase::ReadOptionalIntField(JsonUtils::JsonVal* obj, const char* key, int& outValue, std::string* outError) const{
    if(!JsonUtils::ObjHasKey(obj, key)){
        return true;
    }
    if(JsonUtils::TryGetInt(obj, key, outValue)){
        return true;
    }
    SetManifestError(outError, "Field '" + FieldName(key) + "' must be an integer.");
    return false;
}

bool ManifestSchemaBase::ReadOptionalUInt64Field(JsonUtils::JsonVal* obj, const char* key, std::uint64_t& outValue, std::string* outError) const{
    if(!JsonUtils::ObjHasKey(obj, key)){
        return true;
    }
    if(JsonUtils::TryGetUInt64(obj, key, outValue)){
        return true;
    }
    SetManifestError(outError, "Field '" + FieldName(key) + "' must be an unsigned integer.");
    return false;
}

bool ManifestSchemaBase::ReadStringArray(JsonUtils::JsonVal* arrValue, std::vector<std::string>& outValues, std::string* outError, const char* debugName) const{
    if(!arrValue || !yyjson_is_arr(arrValue)){
        SetManifestError(
            outError,
            std::string("Expected array for ") + (debugName ? debugName : "string array") + "."
        );
        return false;
    }

    outValues.clear();
    const size_t count = yyjson_arr_size(arrValue);
    outValues.reserve(count);
    for(size_t i = 0; i < count; ++i){
        JsonUtils::JsonVal* item = yyjson_arr_get(arrValue, i);
        if(!item || !yyjson_is_str(item)){
            SetManifestError(
                outError,
                std::string("Expected string at ") + (debugName ? debugName : "array") +
                "[" + std::to_string(i) + "]."
            );
            return false;
        }
        const char* s = yyjson_get_str(item);
        outValues.push_back(s ? s : "");
    }
    return true;
}

bool ManifestSchemaBase::ReadStringArrayField(JsonUtils::JsonVal* obj, const char* key, std::vector<std::string>& outValues, std::string* outError, bool required) const{
    JsonUtils::JsonVal* arr = JsonUtils::ObjGetArray(obj, key);
    if(!arr){
        if(required){
            SetManifestError(outError, "Missing required string array field '" + FieldName(key) + "'.");
            return false;
        }
        outValues.clear();
        return true;
    }
    return ReadStringArray(arr, outValues, outError, key);
}

bool ManifestSchemaBase::WriteStringArrayField(yyjson_mut_doc* doc, JsonUtils::JsonMutVal* obj, const char* key, const std::vector<std::string>& values, std::string* outError) const{
    if(values.empty()){
        return true;
    }

    JsonUtils::JsonMutVal* arr = yyjson_mut_obj_add_arr(doc, obj, key);
    if(!arr){
        SetManifestError(outError, "Failed to create array field '" + FieldName(key) + "'.");
        return false;
    }

    for(size_t i = 0; i < values.size(); ++i){
        if(!yyjson_mut_arr_add_strcpy(doc, arr, values[i].c_str())){
            SetManifestError(outError, "Failed to write string array element for field '" + FieldName(key) + "'.");
            return false;
        }
    }

    return true;
}

bool ManifestSchemaBase::WriteStringMapField(yyjson_mut_doc* doc, JsonUtils::JsonMutVal* obj, const char* key, const std::map<std::string, std::string>& values, std::string* outError) const{
    if(values.empty()){
        return true;
    }

    JsonUtils::JsonMutVal* child = yyjson_mut_obj_add_obj(doc, obj, key);
    if(!child){
        SetManifestError(outError, "Failed to create object field '" + FieldName(key) + "'.");
        return false;
    }

    for(std::map<std::string, std::string>::const_iterator it = values.begin(); it != values.end(); ++it){
        if(!JsonUtils::MutObjAddString(doc, child, it->first.c_str(), it->second)){
            SetManifestError(outError, "Failed to write map entry '" + it->first + "' in field '" + FieldName(key) + "'.");
            return false;
        }
    }

    return true;
}

AssetManifestSchema::AssetManifestSchema(){
    Clear();
}

const char* AssetManifestSchema::SchemaType() const{
    return "asset-manifest";
}

int AssetManifestSchema::CurrentVersion() const{
    return 1;
}

void AssetManifestSchema::Clear(){
    bundleAlias.clear();
    rootEntry.clear();
    entries.clear();
}

bool AssetManifestSchema::OnBeforeSave(int, std::string* outError) const{
    return ValidateState(outError);
}

void AssetManifestSchema::ResetManifestState(){
    Clear();
}

bool AssetManifestSchema::DeserializeManifestPayload(JsonUtils::JsonVal* payload, int, std::string* outError){
    if(!ReadOptionalStringField(payload, "bundleAlias", bundleAlias, outError)){
        return false;
    }
    if(!ReadOptionalStringField(payload, "rootEntry", rootEntry, outError)){
        return false;
    }

    JsonUtils::JsonVal* entriesArray = nullptr;
    if(!RequireArrayField(payload, "entries", entriesArray, outError)){
        return false;
    }

    const size_t count = yyjson_arr_size(entriesArray);
    entries.clear();
    entries.reserve(count);

    for(size_t i = 0; i < count; ++i){
        JsonUtils::JsonVal* item = yyjson_arr_get(entriesArray, i);
        if(!item || !yyjson_is_obj(item)){
            SetManifestError(outError, "Field 'entries' must contain only objects.");
            PrefixManifestError(outError, "entries[" + std::to_string(i) + "]: ");
            return false;
        }

        Entry entry;
        if(!RequireStringField(item, "path", entry.path, outError)){
            PrefixManifestError(outError, "entries[" + std::to_string(i) + "]: ");
            return false;
        }
        if(!ReadOptionalStringField(item, "kind", entry.kind, outError)){
            PrefixManifestError(outError, "entries[" + std::to_string(i) + "]: ");
            return false;
        }
        if(entry.kind.empty()){
            entry.kind = "file";
        }

        if(!ReadOptionalStringField(item, "alias", entry.alias, outError) ||
           !ReadOptionalStringField(item, "sourceRef", entry.sourceRef, outError) ||
           !ReadOptionalUInt64Field(item, "size", entry.size, outError) ||
           !ReadOptionalStringField(item, "hash", entry.hash, outError) ||
           !ReadOptionalStringField(item, "compression", entry.compression, outError) ||
           !ReadOptionalBoolField(item, "readonly", entry.readOnly, outError)){
            PrefixManifestError(outError, "entries[" + std::to_string(i) + "]: ");
            return false;
        }

        // Compatibility with an alternate bool-based shape if you choose to use it later.
        if(JsonUtils::ObjHasKey(item, "isDirectory")){
            bool isDirectory = false;
            if(!JsonUtils::TryGetBool(item, "isDirectory", isDirectory)){
                SetManifestError(outError, "Field 'isDirectory' must be a bool.");
                PrefixManifestError(outError, "entries[" + std::to_string(i) + "]: ");
                return false;
            }
            if(JsonUtils::ObjHasKey(item, "kind")){
                const std::string expectedKind = isDirectory ? "directory" : "file";
                if(entry.kind != expectedKind){
                    SetManifestError(outError, "Field 'kind' conflicts with 'isDirectory'.");
                    PrefixManifestError(outError, "entries[" + std::to_string(i) + "]: ");
                    return false;
                }
            }else{
                entry.kind = isDirectory ? "directory" : "file";
            }
        }

        if(JsonUtils::ObjHasKey(item, "tags")){
            JsonUtils::JsonVal* tagsArray = JsonUtils::ObjGetArray(item, "tags");
            if(!ReadStringArray(tagsArray, entry.tags, outError, "tags")){
                PrefixManifestError(outError, "entries[" + std::to_string(i) + "]: ");
                return false;
            }
        }

        entries.push_back(entry);
    }

    return ValidateState(outError);
}

bool AssetManifestSchema::SerializeManifestPayload(yyjson_mut_doc* doc, JsonUtils::JsonMutVal* payload, int, std::string* outError) const{
    if(!bundleAlias.empty() && !JsonUtils::MutObjAddString(doc, payload, "bundleAlias", bundleAlias)){
        SetManifestError(outError, "Failed to write 'bundleAlias'.");
        return false;
    }
    if(!rootEntry.empty() && !JsonUtils::MutObjAddString(doc, payload, "rootEntry", rootEntry)){
        SetManifestError(outError, "Failed to write 'rootEntry'.");
        return false;
    }

    JsonUtils::JsonMutVal* entriesArray = yyjson_mut_obj_add_arr(doc, payload, "entries");
    if(!entriesArray){
        SetManifestError(outError, "Failed to create 'entries' array.");
        return false;
    }

    for(size_t i = 0; i < entries.size(); ++i){
        const Entry& entry = entries[i];
        JsonUtils::JsonMutVal* item = yyjson_mut_arr_add_obj(doc, entriesArray);
        if(!item){
            SetManifestError(outError, "Failed to add entry object to 'entries'.");
            PrefixManifestError(outError, "entries[" + std::to_string(i) + "]: ");
            return false;
        }

        if(!JsonUtils::MutObjAddString(doc, item, "path", entry.path) ||
           !JsonUtils::MutObjAddString(doc, item, "kind", entry.kind)){
            SetManifestError(outError, "Failed to write required asset entry fields.");
            PrefixManifestError(outError, "entries[" + std::to_string(i) + "]: ");
            return false;
        }

        if(!entry.alias.empty() && !JsonUtils::MutObjAddString(doc, item, "alias", entry.alias)){
            SetManifestError(outError, "Failed to write asset entry 'alias'.");
            PrefixManifestError(outError, "entries[" + std::to_string(i) + "]: ");
            return false;
        }
        if(!entry.sourceRef.empty() && !JsonUtils::MutObjAddString(doc, item, "sourceRef", entry.sourceRef)){
            SetManifestError(outError, "Failed to write asset entry 'sourceRef'.");
            PrefixManifestError(outError, "entries[" + std::to_string(i) + "]: ");
            return false;
        }
        if(entry.size > 0 && !JsonUtils::MutObjAddUInt64(doc, item, "size", entry.size)){
            SetManifestError(outError, "Failed to write asset entry 'size'.");
            PrefixManifestError(outError, "entries[" + std::to_string(i) + "]: ");
            return false;
        }
        if(!entry.hash.empty() && !JsonUtils::MutObjAddString(doc, item, "hash", entry.hash)){
            SetManifestError(outError, "Failed to write asset entry 'hash'.");
            PrefixManifestError(outError, "entries[" + std::to_string(i) + "]: ");
            return false;
        }
        if(!entry.compression.empty() && !JsonUtils::MutObjAddString(doc, item, "compression", entry.compression)){
            SetManifestError(outError, "Failed to write asset entry 'compression'.");
            PrefixManifestError(outError, "entries[" + std::to_string(i) + "]: ");
            return false;
        }
        if(entry.readOnly && !JsonUtils::MutObjAddBool(doc, item, "readonly", entry.readOnly)){
            SetManifestError(outError, "Failed to write asset entry 'readonly'.");
            PrefixManifestError(outError, "entries[" + std::to_string(i) + "]: ");
            return false;
        }
        if(!WriteStringArrayField(doc, item, "tags", entry.tags, outError)){
            PrefixManifestError(outError, "entries[" + std::to_string(i) + "]: ");
            return false;
        }
    }

    return true;
}

bool AssetManifestSchema::ValidateState(std::string* outError) const{
    static const std::set<std::string> kKinds = {"directory", "file"};

    std::set<std::string> seenPaths;
    std::set<std::string> seenAliases;
    bool foundRoot = rootEntry.empty();

    for(size_t i = 0; i < entries.size(); ++i){
        const Entry& entry = entries[i];
        const std::string label = "entries[" + std::to_string(i) + "]";

        if(entry.path.empty()){
            SetManifestError(outError, label + ".path must not be empty.");
            return false;
        }
        if(!ValidateManifestKind(entry.kind, kKinds, outError, label)){
            return false;
        }
        if(!seenPaths.insert(entry.path).second){
            SetManifestError(outError, "Duplicate asset manifest entry path: '" + entry.path + "'.");
            return false;
        }
        if(!entry.alias.empty() && !seenAliases.insert(entry.alias).second){
            SetManifestError(outError, "Duplicate asset manifest entry alias: '" + entry.alias + "'.");
            return false;
        }
        if(!rootEntry.empty() && entry.path == rootEntry){
            foundRoot = true;
        }
    }

    if(!foundRoot){
        SetManifestError(outError, "Asset manifest rootEntry '" + rootEntry + "' was not found in entries.");
        return false;
    }

    return true;
}

} // namespace JsonSchema
