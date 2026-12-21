// XML serialization and query contracts across pugixml updates.
#include <TrussC.h>
#include "../../common/tcCoreTest.h"

#include <cstdio>
#include <fstream>
#include <chrono>
#include <sstream>
#include <string>

using namespace std;
using namespace tc;

namespace {
int failures = 0;

void check(const char* name, bool ok) {
    printf("%-64s %s\n", name, ok ? "PASS" : "FAIL");
    if (!ok) ++failures;
}
} // namespace

TC_CORE_TEST_MAIN() {
    Xml xml;
    auto root = xml.addRoot("root");
    root.append_child("empty").text().set("");
    root.append_child("item").append_attribute("value") = 7;
    root.child("item").text().set("text & <markup>");

    // pugixml 1.16 serializes a single empty PCDATA child as an empty tag.
    const string serialized = xml.toString();
    check("empty text serializes as an empty element",
          serialized.find("<empty />") != string::npos);
    check("text is escaped on serialization",
          serialized.find("text &amp; &lt;markup&gt;") != string::npos);

    Xml restored = parseXml(serialized);
    check("empty element survives the round trip", restored.root().child("empty"));
    check("text survives the round trip",
          string(restored.root().child("item").text().get()) == "text & <markup>");
    check("attribute survives the round trip",
          restored.root().child("item").attribute("value").as_int() == 7);
    check("XPath selects by numeric attribute",
          restored.document().select_nodes("/root/item[@value > 5]").size() == 1);

    // Callers using the underlying document can still request paired tags.
    ostringstream paired;
    xml.document().save(paired, "", pugi::format_raw | pugi::format_no_empty_element_tags);
    check("explicit paired-tag formatting is preserved",
          paired.str().find("<empty></empty>") != string::npos);

    Xml invalid;
    check("malformed XML reports failure", !invalid.parse("<root>"));
    check("empty XML reports failure", !invalid.parse(""));
    check("wrapper string rejects trailing NUL", !restored.parse(string("<n/>") + char(0)));

    const auto folder = fs::temp_directory_path() / ("trussc-xml-" +
        to_string(chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(folder);
    const auto path = folder / utf8ToPath("document-テスト.xml");
    auto write = [&](const string& text) {
        ofstream file(path, ios::binary);
        file.write(text.data(), static_cast<streamsize>(text.size()));
    };
    for (int width : {1, 2, 4}) {
        for (bool bigEndian : {false, true}) {
            if (width == 1 && bigEndian) continue; // UTF-8 has no byte-order variants.
            auto encode = [&](const string& text) {
                string bytes;
                if (width == 2) bytes = bigEndian ? string("\xfe\xff", 2) : string("\xff\xfe", 2);
                if (width == 4) bytes = bigEndian ? string("\0\0\xfe\xff", 4) : string("\xff\xfe\0\0", 4);
                for (unsigned char value : text) {
                    for (int byte = 0; byte < width; ++byte)
                        bytes += (byte == (bigEndian ? width - 1 : 0)) ? char(value) : char(0);
                }
                return bytes;
            };
            write(encode("<encoded/>"));
            check("file wrapper accepts encoded XML", restored.load(path) && string(restored.root().name()) == "encoded");
            write(encode(string("<n/>") + char(0) + "<tail/>"));
            check("file wrapper rejects encoded internal NUL and preserves document",
                  !restored.load(path) && string(restored.root().name()) == "encoded");
            write(encode(string("<n/>") + char(0)));
            check("file wrapper rejects encoded trailing NUL and preserves document",
                  !restored.load(path) && string(restored.root().name()) == "encoded");
        }
    }
    int warnings = 0;
    auto listener = getLogger().onLog.listen([&](LogEventArgs& event) {
        if (event.level == LogLevel::Warning) ++warnings;
    });
    struct EncodingCase { const char* name; pugi::xml_encoding encoding; };
    for (const auto& entry : {
            EncodingCase{"UTF-8", pugi::encoding_utf8}, {"uTf-16", pugi::encoding_utf16},
            {"utf-16le", pugi::encoding_utf16_le}, {"UTF-16BE", pugi::encoding_utf16_be},
            {"UTF-32", pugi::encoding_utf32}, {"utf-32le", pugi::encoding_utf32_le},
            {"uTf-32bE", pugi::encoding_utf32_be}, {"ISO-8859-1", pugi::encoding_latin1},
            {"latin1", pugi::encoding_latin1}}) {
        Xml encoded;
        encoded.addDeclaration("1.0", entry.name);
        encoded.addRoot("root").text().set("caf\xc3\xa9");
        const auto text = encoded.toString();
        ostringstream expectedText;
        encoded.document().save(expectedText, "  ", pugi::format_default, pugi::encoding_utf8);
        check("toString always returns UTF-8 text", text == expectedText.str());
        Xml decoded;
        check("toString UTF-8 text round trips through parse", decoded.parse(text)
            && string(decoded.root().text().get()) == "caf\xc3\xa9");
        check("toString preserves the declaration", text.find(entry.name) != string::npos);
        check("toString with supported declaration does not warn", warnings == 0);
        ostringstream expected;
        encoded.document().save(expected, "  ", pugi::format_default, entry.encoding);
        check("save encoded XML", bool(encoded.save(path)));
        ifstream file(path, ios::binary);
        const string saved((istreambuf_iterator<char>(file)), istreambuf_iterator<char>());
        check("save uses declared encoding bytes", saved == expected.str());
        check("load saved encoding round trip", restored.load(path)
            && string(restored.root().text().get()) == "caf\xc3\xa9");
    }
    for (const char* name : {"", "UTF-8", "uTf8"}) {
        Xml unchanged;
        unchanged.addRoot("root").text().set("caf\xc3\xa9");
        if (*name) unchanged.addDeclaration("1.0", name);
        ostringstream expected;
        unchanged.document().save(expected, "  ");
        check("default and UTF-8 output stay unchanged", unchanged.toString() == expected.str());
        check("default and UTF-8 save succeed", bool(unchanged.save(path)));
    }
    check("default and UTF-8 output do not warn", warnings == 0);
    Xml unsupported;
    unsupported.addDeclaration("1.0", "Shift_JIS");
    unsupported.addRoot("root").text().set("caf\xc3\xa9");
    for (int attempt = 0; attempt < 2; ++attempt) {
        check("unsupported encoding uses UTF-8", unsupported.toString().find("caf\xc3\xa9") != string::npos);
        check("toString with unsupported declaration does not warn", warnings == attempt);
        check("unsupported encoding save succeeds", bool(unsupported.save(path)));
        ifstream file(path, ios::binary);
        const string saved((istreambuf_iterator<char>(file)), istreambuf_iterator<char>());
        check("unsupported encoding save writes UTF-8", saved == unsupported.toString());
    }
    check("unsupported encoding warns on every save", warnings == 2);
    fs::remove_all(folder);
    printf("%d failed\n", failures);
    return failures ? 1 : 0;
}
