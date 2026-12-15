#pragma once

#include "briefutil/localization.h"
#include "briefutil/sender_profile.h"
#include "briefutil/typography_config.h"

#include <QList>
#include <QObject>
#include <QString>
#include <QUrl>
#include <QVariantMap>

#include <string>
#include <vector>

class QFileSystemWatcher;
class QTimer;
class QWindow;

class Proxy: public QObject
{
    Q_OBJECT

signals:
    void pdf_generated(bool success, const QString& message);
    void sender_templates_changed();

public:
    explicit Proxy(QObject* parent = nullptr);
    Q_INVOKABLE QList<QString> get_sender_templates() const;
    Q_INVOKABLE void make_pdf(
        int            from,
        const QString& to,
        const QString& subject,
        const QString& body);

    Q_INVOKABLE void set_window_dark_mode(
        QWindow*       window,
        bool           dark);

    Q_INVOKABLE void save_dark_mode(
        bool           dark);
    Q_INVOKABLE bool    load_dark_mode() const;
    Q_INVOKABLE QString get_build_caption() const;
    Q_INVOKABLE QString get_build_details() const;

    // Settings
    Q_INVOKABLE QString get_font_sans() const;
    Q_INVOKABLE QString get_font_sans_bold() const;
    Q_INVOKABLE QString get_font_sans_italic() const;
    Q_INVOKABLE QString get_font_sans_bold_italic() const;
    Q_INVOKABLE QString get_font_mono() const;
    Q_INVOKABLE double  get_body_size() const;
    Q_INVOKABLE double  get_body_leading() const;
    Q_INVOKABLE double  get_header_font_scale_percent() const;
    Q_INVOKABLE double  get_body_font_scale_percent() const;
    Q_INVOKABLE double  get_footer_font_scale_percent() const;
    Q_INVOKABLE QString get_template_dir() const;
    Q_INVOKABLE QString get_layout_preset() const;

    Q_INVOKABLE void set_font_sans(const QString& v);
    Q_INVOKABLE void set_font_sans_bold(const QString& v);
    Q_INVOKABLE void set_font_sans_italic(const QString& v);
    Q_INVOKABLE void set_font_sans_bold_italic(const QString& v);
    Q_INVOKABLE void set_font_mono(const QString& v);
    Q_INVOKABLE void set_body_size(double v);
    Q_INVOKABLE void set_body_leading(double v);
    Q_INVOKABLE void set_header_font_scale_percent(double v);
    Q_INVOKABLE void set_body_font_scale_percent(double v);
    Q_INVOKABLE void set_footer_font_scale_percent(double v);
    Q_INVOKABLE void set_template_dir(const QString& v);
    Q_INVOKABLE void set_layout_preset(const QString& v);

    Q_INVOKABLE bool    validate_font_value(const QString& v, const QString& role = QString()) const;
    Q_INVOKABLE bool    validate_directory_syntax_and_root(const QString& v) const;
    Q_INVOKABLE QUrl    folder_url(const QString& path) const;
    Q_INVOKABLE QString folder_path(const QUrl& url) const;

    Q_INVOKABLE QVariantMap get_sender_profile(int index) const;
    Q_INVOKABLE int sender_profile_index(const QVariantMap& original) const;
    // An empty original creates a profile. Return its row or -1 on failure.
    Q_INVOKABLE int save_sender_profile(const QVariantMap& original, const QVariantMap& profile);
    Q_INVOKABLE int  clone_sender_profile(const QVariantMap& original);
    Q_INVOKABLE bool delete_sender_profile(const QVariantMap& original);

    Q_INVOKABLE bool    validate_profile_image_name(const QString& v) const;
    Q_INVOKABLE bool    validate_hex_color(const QString& v) const;
    Q_INVOKABLE QString import_template_image(const QUrl& source_url) const;

private:
    struct Sender_profile_entry
    {
        Sender_profile profile;
        QString        path;
        std::string    source_sha256;
    };

    void load_settings();
    void save_settings() const;
    void discover_profiles();
    int  verified_profile_index(const QVariantMap& original) const;
    bool profile_name_exists(const QString& name, int exclude_index) const;
    void update_font_and_save(QString& slot, const QString& v);
    void install_template_watcher();
    Localization current_localization(const Sender_profile& profile) const;

    QString                m_sender_template_dir;
    QString                m_output_dir;
    std::vector<Sender_profile_entry>
                           m_profiles;
    QString                m_font_sans_input;
    QString                m_font_sans_bold_input;
    QString                m_font_sans_italic_input;
    QString                m_font_sans_bold_italic_input;
    QString                m_font_mono_input;
    QString                m_layout_preset    = "din_5008_form_b";
    QString                m_build_caption;
    QString                m_build_details;
    Theme_config           m_theme;
    bool                   m_dark_mode        = false;
    QFileSystemWatcher*    m_template_watcher = nullptr;
    QTimer*                m_discover_timer   = nullptr;
};
