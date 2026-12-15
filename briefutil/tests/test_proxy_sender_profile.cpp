#include "proxy.h"
#include "briefutil/sender_profile.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QTemporaryDir>
#include <QUrl>
#include <QVariantMap>

#include <cstdio>
#include <cstdlib>
#include <string>

static void require(bool condition, const char* message)
{
    if (!condition) {
        std::fprintf(stderr, "FAIL: %s\n", message);
        std::exit(1);
    }
}

static std::string qs(const QString& s)
{
    return s.toStdString();
}

static QJsonObject read_json_object(const QString& path)
{
    QFile file(path);
    require(file.open(QIODevice::ReadOnly), "could not read profile JSON");

    QJsonParseError error;
    const auto doc = QJsonDocument::fromJson(file.readAll(), &error);
    require(error.error == QJsonParseError::NoError, "profile JSON did not parse");
    require(doc.isObject(), "profile JSON should be an object");
    return doc.object();
}

static QVariantMap editable_profile_payload(const Proxy& proxy)
{
    auto payload = proxy.get_sender_profile(0);
    require(!payload.isEmpty(), "proxy should return an editable profile");
    return payload;
}

static void configure_proxy(const QTemporaryDir& root, const QString& template_dir)
{
    qputenv("BRIEFUTIL_TEMPLATE_DIR", template_dir.toLocal8Bit());
    qputenv("BRIEFUTIL_OUTPUT_DIR", root.filePath("output").toLocal8Bit());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, root.path());
    QSettings::setPath(QSettings::IniFormat, QSettings::SystemScope, root.path());
}

static void require_simple_save_drops_stale_invalid_logo()
{
    QTemporaryDir root;
    require(root.isValid(), "could not create temporary directory");

    const QString profile_path = root.filePath("stale-logo.json");
    Sender_profile initial;
    initial.id            = "Stale Logo";
    initial.language      = "en";
    initial.style         = Profile_style::SIMPLE;
    initial.sender_lines  = { "Sender" };

    std::string error;
    require(save_sender_profile(initial, qs(profile_path), &error),
        "could not write initial profile fixture");

    configure_proxy(root, root.path());
    Proxy proxy;
    require(proxy.get_sender_templates().size() == 1,
        "proxy should discover the initial profile");
    if (proxy.validate_font_value("Noto Sans", "sans") &&
        proxy.validate_font_value("Noto Sans", "sans_bold") &&
        proxy.validate_font_value("Noto Sans", "sans_italic") &&
        proxy.validate_font_value("Noto Sans", "sans_bold_italic"))
    {
        require(proxy.get_font_sans()             == "Noto Sans" &&
                proxy.get_font_sans_bold()        == "Noto Sans" &&
                proxy.get_font_sans_italic()      == "Noto Sans" &&
                proxy.get_font_sans_bold_italic() == "Noto Sans",
            "proxy should prefer the installed print font for a new configuration");
    }

    const auto original = editable_profile_payload(proxy);
    auto simple_payload = original;
    simple_payload.insert("style", "simple");
    simple_payload.insert("logoImage", "C:/Windows/system32/evil.png");
    require(proxy.save_sender_profile(original, simple_payload) == 0,
        "simple proxy save should ignore a stale invalid logo image");

    const auto saved_json = read_json_object(profile_path);
    require(saved_json.value("style").toString() == "simple",
        "simple proxy save should keep simple style");
    require(saved_json.value("logo_image").toString().isEmpty(),
        "simple proxy save should clear stale logo_image");

    auto loaded = load_sender_profile(qs(profile_path));
    require(loaded.ok, "saved simple profile should reload with strict loader");
    require(loaded.profile.logo_image.empty(),
        "strict reload should see an empty simple logo image");

    auto saved_payload = proxy.get_sender_profile(0);
    require(saved_payload.value("logoImage").toString().isEmpty(),
        "proxy in-memory profile should also clear the simple logo image");

    auto commercial_payload = editable_profile_payload(proxy);
    commercial_payload.insert("style", "commercial");
    commercial_payload.insert("logoImage", "C:/Windows/system32/evil.png");
    commercial_payload.insert("topRuleColor", "#C8C8C8");
    require(proxy.save_sender_profile(saved_payload, commercial_payload) < 0,
        "commercial proxy save should reject an invalid logo image");
}

static void write_file(const QString& path, const QByteArray& bytes, const char* what)
{
    QFile file(path);
    require(file.open(QIODevice::WriteOnly), what);
    require(file.write(bytes) == bytes.size(), what);
}

static QByteArray read_file(const QString& path, const char* what)
{
    QFile file(path);
    require(file.open(QIODevice::ReadOnly), what);
    return file.readAll();
}

static void require_settings_and_folder_paths()
{
    QTemporaryDir root;
    require(root.isValid(), "could not create temporary directory");
    const QString selected = root.filePath("Templates #1 100%");
    const QString saved    = root.filePath("Saved");
    configure_proxy(root, selected);

    QSettings settings(QSettings::IniFormat, QSettings::UserScope, "briefutil", "briefutil");
    settings.setValue("paths/template_dir", saved);
    settings.setValue("layout/preset", "us_letter");

    Proxy proxy;
    require(QDir(proxy.get_template_dir()) == QDir(selected),
        "template environment override should take precedence over settings");
    require(proxy.get_layout_preset() == "us_letter", "proxy should load isolated settings");
    proxy.set_layout_preset("din_5008_form_a");
    require(settings.value("layout/preset").toString() == "din_5008_form_a",
        "proxy should save in the configured settings store");
    require(settings.value("paths/template_dir").toString() == saved,
        "an environment override should not replace the saved template directory");

    require(proxy.validate_directory_syntax_and_root(selected + "/more"),
        "a new directory on an existing drive should be allowed");
    require(!proxy.validate_directory_syntax_and_root("C:relative"),
        "a drive-relative directory is not an absolute path");
    require(!proxy.validate_directory_syntax_and_root(":/icons"),
        "Qt resources are not a local template directory");

    for (const auto& path : {selected, QString("/home/anna/Letters"), QString("//host/share/Letters")}) {
        require(proxy.folder_url(path) == QUrl::fromLocalFile(path),
            "folder selection should start at the encoded local path");
        require(proxy.folder_path(QUrl::fromLocalFile(path)) == path,
            "folder selection should retain roots, network hosts and literal path characters");
    }

    const QString directory = root.filePath("fonts.ttf");
    require(QDir().mkpath(directory), "could not create a directory named like a font");
    require(!proxy.validate_font_value(directory, "sans"), "a directory cannot supply a font");
}

static void require_edits_follow_the_loaded_profile()
{
    QTemporaryDir root;
    require(root.isValid(), "could not create temporary directory");
    const QDir first(root.filePath("first"));
    const QDir second(root.filePath("second"));
    require(first.mkpath(".") && second.mkpath("."), "could not create template directories");
    const QString first_path  = first.filePath("Sender.json");
    const QString second_path = second.filePath("Sender.json");
    const QByteArray initial = R"({"id":"Sender","email":"anna@example.com"})";
    write_file(first_path,  initial, "could not write first sender");
    write_file(second_path, initial, "could not write second sender");
    configure_proxy(root, first.path());
    Proxy proxy;
    const auto original = editable_profile_payload(proxy);
    auto edited = original;
    edited.insert("email", "edited@example.com");

    proxy.set_template_dir(second.path());
    require(proxy.sender_profile_index(original) < 0, "another directory cannot own this edit");
    require(proxy.save_sender_profile(original, edited) < 0, "save must refuse a replaced row");
    require(!proxy.delete_sender_profile(original), "remove must refuse a replaced row");
    require(read_file(second_path, "replacement sender missing") == initial,
        "a matching row in a new directory should remain untouched");

    proxy.set_template_dir(first.path());
    write_file(first.filePath("A.json"), R"({"id":"A"})", "could not insert an earlier sender");
    proxy.set_template_dir(first.path());
    require(proxy.sender_profile_index(original) == 1, "an unchanged sender should follow its file");
    require(proxy.save_sender_profile(original, edited) == 1, "edit should use the reordered row");
    require(read_json_object(first_path).value("email").toString() == "edited@example.com",
        "edit should reach the original file");

    const auto current = proxy.get_sender_profile(1);
    auto external_data = read_json_object(first_path);
    // Both language codes map to the same editor value.
    external_data.insert("language", "fr");
    const auto external = QJsonDocument(external_data).toJson();
    write_file(first_path, external, "could not simulate an external edit");
    require(proxy.save_sender_profile(current, original) < 0, "save must detect external edits");
    require(!proxy.delete_sender_profile(current), "remove must detect external edits");
    require(read_file(first_path, "externally edited sender missing") == external,
        "external edits should survive before watcher delivery");
    proxy.set_template_dir(first.path());
    require(proxy.sender_profile_index(current) == 1, "the edited file should still be selectable");
    require(proxy.get_sender_profile(1).value("language") == current.value("language"),
        "the external edit should have an unchanged language in the form");
    require(proxy.save_sender_profile(current, original) < 0,
        "an edit from the previous revision must still fail after rediscovery");
    require(!proxy.delete_sender_profile(current), "only the newly loaded revision may be removed");
}

static void require_new_profiles_survive_discovery()
{
    QTemporaryDir root;
    require(root.isValid(), "could not create temporary directory");
    const QDir dir(root.filePath("templates"));
    require(dir.mkpath("."), "could not create template directory");
    const QString occupied = dir.filePath("New Profile.json");
    const QByteArray user_file = R"({"id":"Another sender"})";
    write_file(occupied, user_file, "could not create existing profile");
    configure_proxy(root, dir.path());
    Proxy proxy;

    QVariantMap draft;
    draft.insert("id", "New Profile");
    const int index = proxy.save_sender_profile({}, draft);
    require(index >= 0, "a draft should use a free file name on first save");
    require(proxy.save_sender_profile({}, draft) < 0, "new profiles need a unique name");
    require(read_file(occupied, "existing profile missing") == user_file,
        "a draft must not overwrite an existing file");

    draft.insert("id", ".Company");
    require(proxy.save_sender_profile(proxy.get_sender_profile(index), draft) == index,
        "a leading dot is valid in a display name");
    const auto renamed = proxy.get_sender_profile(index);
    const int clone = proxy.clone_sender_profile(renamed);
    require(clone >= 0, "could not clone the renamed profile");
    const auto copied = proxy.get_sender_profile(clone);
    proxy.set_template_dir(dir.path());
    require(proxy.sender_profile_index(renamed) >= 0 && proxy.sender_profile_index(copied) >= 0,
        "renamed and cloned profiles should remain discoverable");
    require(proxy.get_sender_profile(proxy.sender_profile_index(renamed)) == renamed,
        "the renamed profile should retain its saved revision after discovery");
    require(proxy.delete_sender_profile(copied), "the selected copy should be removable");
    require(proxy.sender_profile_index(renamed) >= 0, "removing a copy should keep the original");
}

// Nothing in the user's template directory is briefutil's to delete, whatever
// it is called. The file below wears the exact name the importer derives for
// its own working copy, and it is the user's. The oracle is consent: briefutil
// may delete only what it created, and a filename is not proof that it created
// anything.
static void require_import_leaves_a_matching_user_file_alone()
{
    QTemporaryDir root;
    require(root.isValid(), "could not create temporary directory");

    const QString template_dir = root.filePath("templates");
    require(QDir().mkpath(template_dir), "could not create the template directory");

    configure_proxy(root, template_dir);
    Proxy proxy;

    const QByteArray sentinel  = "SENTINEL-USER-DATA-DO-NOT-DELETE";
    const QString    user_path = QDir(template_dir).filePath("signature.png.importing");
    write_file(user_path, sentinel, "could not create the user file");

    const QByteArray image      = "PNG-PAYLOAD-BYTES";
    const QString    source_dir = root.filePath("source");
    require(QDir().mkpath(source_dir), "could not create the import source directory");
    const QString source_path = QDir(source_dir).filePath("signature.png");
    write_file(source_path, image, "could not create the import source");

    const QString imported = proxy.import_template_image(QUrl::fromLocalFile(source_path));
    require(imported == "signature.png", "importing should claim the free asset name");
    require(
        read_file(QDir(template_dir).filePath(imported), "the imported asset should exist") == image,
        "the imported asset should hold the source bytes");

    require(
        read_file(user_path, "importing must not delete a user file") == sentinel,
        "importing must leave a user file byte-identical");
    require(
        !QDir(template_dir).exists(".briefutil-staging"),
        "importing must not leave its staging directory behind");
}

int main(int argc, char* argv[])
{
    QCoreApplication app(argc, argv);

    require_simple_save_drops_stale_invalid_logo();
    require_import_leaves_a_matching_user_file_alone();
    require_settings_and_folder_paths();
    require_edits_follow_the_loaded_profile();
    require_new_profiles_survive_discovery();

    std::printf("All proxy sender profile tests passed.\n");
    return 0;
}
