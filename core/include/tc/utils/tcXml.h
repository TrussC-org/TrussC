#pragma once

// =============================================================================
// tcXml.h - XML read/write
// pugixml wrapper
// =============================================================================

#include <string>
#include <sstream>
#include <fstream>
#include "pugixml/pugixml.hpp"
#include "tcLog.h"
#include "tcLoadResult.h"
#include "impl/tcDocumentInput.h"
#include "impl/tcImportError.h"
#include "tcUtils.h"   // getDataPath

namespace trussc {

// Type aliases for pugixml
using XmlDocument = pugi::xml_document;
using XmlNode = pugi::xml_node;
using XmlAttribute = pugi::xml_attribute;
using XmlParseResult = pugi::xml_parse_result;

// ---------------------------------------------------------------------------
// Xml class - XML document wrapper
// ---------------------------------------------------------------------------
class Xml {
public:
    Xml() = default;

    // Load from file (relative paths resolved via getDataPath, like loadJson)
    LoadResult load(const fs::path& path) {
        try {
            const fs::path fullPath = internal::resolveLoadPath(path);
            auto checked = internal::checkLoadFile(fullPath, "Xml");
            if (!checked) return checked;
            // The filesystem path overload preserves native Windows paths.
            std::error_code ec;
            if (fs::file_size(fullPath, ec) > 16u * 1024u * 1024u && !ec)
                logNotice("Xml") << "loading a local document larger than 16 MiB: " << fullPath;
            std::ifstream stream(fullPath, std::ios::binary);
            if (!stream.is_open()) return internal::reportMissingLoad(fullPath, "Xml");
            std::string input;
            const char* readError = nullptr;
            if (!internal::readDocumentBytes(stream, input, &readError)) {
                const auto message = "failed to read the complete XML document: " +
                    internal::pathToDisplayUtf8(path) + (readError ? " - " + std::string(readError) : "");
                internal::reportImportError("Xml", message.c_str());
                return LoadResult::fail(LoadError::DecodeFailed, message);
            }
            XmlDocument parsed;
            auto result = parseDocument(input, pugi::encoding_auto, parsed);
            if (!result) {
                result.message = internal::pathToDisplayUtf8(path) + " - " + result.message;
                internal::reportImportError("Xml", result.message.c_str());
                return result;
            }
            logVerbose() << "XML loaded: " << fullPath;
            doc_ = std::move(parsed);
            return result;
        } catch (const std::exception&) {
            internal::reportImportError("Xml", "XML load failed: ", path);
            try {
                return LoadResult::fail(LoadError::Unknown,
                    "XML load failed: " + internal::pathToDisplayUtf8(path));
            } catch (...) {
                // Preserve the existing recovery under persistent allocation failure.
                return LoadResult::fail(LoadError::Unknown);
            }
        }
    }

    // Load from UTF-8 text regardless of the declaration
    LoadResult parse(const std::string& str) {
        try {
            if (str.size() > 16u * 1024u * 1024u)
                logNotice("Xml") << "parsing a document larger than 16 MiB";
            XmlDocument parsed;
            auto result = parseDocument(str, pugi::encoding_utf8, parsed);
            if (!result) internal::reportImportError("Xml", result.message.c_str());
            else doc_ = std::move(parsed);
            return result;
        } catch (const std::exception&) {
            internal::reportImportError("Xml", "XML parse failed");
            try {
                return LoadResult::fail(LoadError::Unknown, "XML parse failed");
            } catch (...) {
                return LoadResult::fail(LoadError::Unknown);
            }
        }
    }

    // Save to file (relative paths resolved via getDataPath, like saveJsonFile;
    // a missing parent folder is created; a path inside the app bundle is
    // refused, use getUserDataPath())
    SaveResult save(const fs::path& path, const std::string& indent = "  ") const {
        std::string text;
        try {
            std::ostringstream stream;
            stream.exceptions(std::ios::badbit | std::ios::failbit);
            doc_.save(stream, indent.c_str(), pugi::format_default, outputEncoding());
            text = stream.str();
        } catch (const std::exception& e) {
            return internal::reportSaveFailure(SaveResult::fail(SaveError::WriteFailed,
                "XML serialize error: " + internal::pathToDisplayUtf8(path) + " - " + e.what()), "Xml");
        }
        fs::path fullPath;
        auto prepared = internal::prepareOutputPath(path, fullPath, "Xml");
        if (!prepared) return prepared;
        return internal::atomicWrite(fullPath, text.data(), text.size(), "Xml");
    }

    // Convert to UTF-8 text regardless of the declaration
    std::string toString(const std::string& indent = "  ") const {
        std::ostringstream oss;
        doc_.save(oss, indent.c_str(), pugi::format_default, pugi::encoding_utf8);
        return oss.str();
    }

    // Get root node
    XmlNode root() {
        return doc_.document_element();
    }

    // Get root node (const)
    XmlNode root() const {
        return doc_.document_element();
    }

    // Add new root node
    XmlNode addRoot(const std::string& name) {
        return doc_.append_child(name.c_str());
    }

    // Find child node by name
    XmlNode child(const std::string& name) {
        return doc_.child(name.c_str());
    }

    // Access to internal document
    XmlDocument& document() { return doc_; }
    const XmlDocument& document() const { return doc_; }

    // Check if empty
    bool empty() const { return doc_.empty(); }

    // Add XML declaration
    void addDeclaration(const std::string& version = "1.0",
                        const std::string& encoding = "UTF-8") {
        auto decl = doc_.prepend_child(pugi::node_declaration);
        decl.append_attribute("version") = version.c_str();
        decl.append_attribute("encoding") = encoding.c_str();
    }

private:
    static LoadResult parseDocument(const std::string& input, pugi::xml_encoding encoding,
                                    XmlDocument& parsed) {
        const auto result = parsed.load_buffer(input.data(), input.size(), pugi::parse_default, encoding);
        // Use the detected encoding for files: UTF-16/32 contain ordinary zero
        // bytes. The synthetic terminator is not part of this input.
        const auto nulPosition = findFileTerminator(input, result.encoding);
        if (nulPosition != std::string::npos)
            return LoadResult::fail(LoadError::DecodeFailed,
                "invalid XML document: raw NUL at byte " + std::to_string(nulPosition + 1));
        if (!result)
            return LoadResult::fail(LoadError::DecodeFailed,
                "invalid XML at byte " + std::to_string(result.offset + 1) + ": invalid syntax");
        return LoadResult::success();
    }

    pugi::xml_encoding outputEncoding() const {
        for (auto node : doc_.children()) {
            if (node.type() != pugi::node_declaration) continue;
            std::string name = node.attribute("encoding").value();
            for (char& c : name) {
                if (c >= 'A' && c <= 'Z') c = char(c + ('a' - 'A'));
            }
            if (name.empty() || name == "utf-8" || name == "utf8") return pugi::encoding_utf8;
            if (name == "utf-16" || name == "utf16") return pugi::encoding_utf16;
            if (name == "utf-16le" || name == "utf16le") return pugi::encoding_utf16_le;
            if (name == "utf-16be" || name == "utf16be") return pugi::encoding_utf16_be;
            if (name == "utf-32" || name == "utf32") return pugi::encoding_utf32;
            if (name == "utf-32le" || name == "utf32le") return pugi::encoding_utf32_le;
            if (name == "utf-32be" || name == "utf32be") return pugi::encoding_utf32_be;
            if (name == "iso-8859-1" || name == "latin1" || name == "latin-1") return pugi::encoding_latin1;
            logWarning("Xml") << "unsupported XML output encoding: " << node.attribute("encoding").value()
                              << "; writing UTF-8";
            return pugi::encoding_utf8;
        }
        return pugi::encoding_utf8;
    }

    static size_t findFileTerminator(const std::string& input, pugi::xml_encoding encoding) {
        size_t width = 1;
        if (encoding == pugi::encoding_utf16_le || encoding == pugi::encoding_utf16_be) width = 2;
        if (encoding == pugi::encoding_utf32_le || encoding == pugi::encoding_utf32_be) width = 4;
        for (size_t offset = 0; offset + width <= input.size(); offset += width) {
            bool zero = true;
            for (size_t byte = 0; byte < width; ++byte)
                if (input[offset + byte] != '\0') zero = false;
            if (zero) return offset;
        }
        return std::string::npos;
    }

    XmlDocument doc_;
};

// ---------------------------------------------------------------------------
// Utility functions
// ---------------------------------------------------------------------------

// Load XML from file
inline Xml loadXml(const fs::path& path) {
    Xml xml;
    xml.load(path);
    return xml;
}

// Parse XML from string
inline Xml parseXml(const std::string& str) {
    Xml xml;
    xml.parse(str);
    return xml;
}

// Report success separately from the value, like loadJson/parseJson.
// A failure preserves out and its node handles.
TC_LUA_SKIP inline LoadResult loadXml(const fs::path& path, Xml& out) {
    return out.load(path);
}

TC_LUA_SKIP inline LoadResult parseXml(const std::string& str, Xml& out) {
    return out.parse(str);
}

} // namespace trussc
