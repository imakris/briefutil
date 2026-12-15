#include "briefutil/invoice_service.h"

#include "briefutil/document_model.h"
#include "briefutil/owned_staging.h"
#include "briefutil/path_utils.h"
#include "briefutil/pdf_measurement.h"
#include "briefutil/pdf_renderer.h"
#include "rich_text_layout.h"
#include "invoice_document.h"

#include <QByteArray>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QLockFile>
#include <QRegularExpression>
#include <QString>

#include <mark2haru/table_layout.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace briefutil {
namespace {

constexpr qint64 k_max_json_bytes   = 1024 * 1024;

constexpr float  k_left_mm          = 25.0f;
constexpr float  k_width_mm         = 160.0f;
constexpr float  k_page_bottom_mm   = 270.0f;
constexpr float  k_cell_padding_pt  = 4.0f;

constexpr float  k_content_left_mm  = k_left_mm + k_cell_padding_pt / k_pts_per_mm;
constexpr float  k_content_width_mm = k_width_mm - 2.0f * k_cell_padding_pt / k_pts_per_mm;

Generation_result failure(const std::string& message)
{
    Generation_result result;
    result.message = message;
    return result;
}

// Qt validates the JSON syntax but may round a decimal such as
// 1999.99999999999999 to an integer. In the copy used for field validation,
// keep every non-integral number recognizably fractional. This lets the
// schema decide which fields require integers and leaves metadata admissible.
QJsonObject invoice_fields(const QByteArray& bytes, const QJsonObject& object)
{
    // Skip entire strings so quoted numbers and escaped quotes are inert.
    // Capture integer digits, fraction and exponent. Qt may accept .5 or 2.
    // as numbers, so catch any decimal point outside the JSON number grammar.
    static const QRegularExpression tokens(
        R"json("(?:[^"\\]++|\\.)*+"|-?([0-9]+)(?:\.([0-9]+))?(?:[eE]([+-]?[0-9]+))?|(\.))json");
    static const QRegularExpression nonzero("[1-9]");
    const QString source = QString::fromUtf8(bytes);
    QString checked      = source;
    auto matches = tokens.globalMatch(source);
    while (matches.hasNext()) {
        const auto token = matches.next();
        if (token.capturedLength(4)) {
            return {};
        }
        const auto places = token.capturedLength(2) - token.capturedView(3).toInt();
        if (places <= 0) {
            continue;
        }
        const QString digits = token.captured(1) + token.captured(2);
        if (digits.right(places).contains(nonzero)) {
            // Equal-length replacements preserve offsets for subsequent tokens.
            const auto length = token.capturedLength();
            checked.replace(token.capturedStart(), length, QStringLiteral("0.5").leftJustified(length));
        }
    }
    if (!matches.isValid()) {
        return {};
    }
    if (checked == source) {
        return object;
    }

    auto fields = QJsonDocument::fromJson(checked.toUtf8()).object();
    // Both the receipt and the reserved-document comparison use the original
    // seller snapshot, including fields outside the renderer's schema.
    if (object.contains("seller")) {
        fields.insert("seller", object.value("seller"));
    }
    return fields;
}

bool read_json(
    const std::string& path, QByteArray& bytes, QJsonObject& object, std::string& error)
{
    QFile file(QString::fromStdString(path));
    if (!file.open(QIODevice::ReadOnly)) {
        error = "Cannot read JSON input, or it exceeds 1 MiB.";
        return false;
    }
    bytes = file.read(k_max_json_bytes + 1);
    if (file.error() != QFileDevice::NoError || bytes.size() > k_max_json_bytes) {
        error = "Cannot read JSON input, or it exceeds 1 MiB.";
        return false;
    }
    QJsonParseError parse_error;
    const auto document = QJsonDocument::fromJson(bytes, &parse_error);
    if (parse_error.error != QJsonParseError::NoError || !document.isObject()) {
        error = "Expected a JSON object.";
        return false;
    }
    object = invoice_fields(bytes, document.object());
    return true;
}

QString text(const QJsonObject& object, const char* name)
{
    return object.value(name).toString();
}

std::string display_text(const QString& text)
{
    return normalize_line_endings(text.toStdString());
}

QString digest(const QByteArray& bytes)
{
    return QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
}

bool color(const QJsonObject& object, const char* key, color_t& result)
{
    if (!object.contains(key)) {
        return true;
    }
    const QString value = text(object, key);
    static const QRegularExpression pattern(QRegularExpression::anchoredPattern("#[0-9A-Fa-f]{6}"));
    if (!pattern.match(value).hasMatch()) {
        return false;
    }
    result = {
        value.mid(1, 2).toUInt(nullptr, 16) / 255.0f,
        value.mid(3, 2).toUInt(nullptr, 16) / 255.0f,
        value.mid(5, 2).toUInt(nullptr, 16) / 255.0f,
    };
    return true;
}

class Invoice_layout
{
public:
    Invoice_layout(const Pdf_measurement& measurement, color_t banner, color_t rule)
    :
        m_measurement(measurement),
        m_banner(banner),
        m_rule(rule)
    {
        new_page();
    }

    void new_page()
    {
        m_document.pages.emplace_back();
        m_y = 25.0f;
    }

    void reserve(float height)
    {
        if (m_y + height > k_page_bottom_mm) {
            new_page();
        }
    }

    void line(const std::string& value, Font_id font = Font_id::SANS, float size = 10.0f)
    {
        const float height = pt_to_mm(size + 4.0f);
        reserve(height);
        elements().push_back(Text_block{ k_content_left_mm, m_y, k_content_width_mm, value, font, size });
        m_y += height;
    }

    void paragraph(const QString& value, float size = 10.0f)
    {
        for (const auto& line_text : m_measurement.wrap_text(
            display_text(value), Font_id::SANS, size, k_content_width_mm))
        {
            line(line_text, Font_id::SANS, size);
        }
        m_y += 3.0f;
    }

    bool seller_banner(const QString& name)
    {
        const auto value = display_text(name);
        // A multiline name can use the space above the usual title position.
        // If necessary, use the same size as the seller details below.
        for (const float size : { 17.0f, 8.5f }) {
            const auto metrics = m_measurement.measure_text(
                value, Font_id::SANS, size, size + 3.0f, k_width_mm, true);
            const auto top = std::min(35.0f, 51.0f - pt_to_mm(metrics.height_pt));
            if (top >= 3.0f) {
                elements().push_back(Text_block{
                    k_left_mm, top, k_width_mm, value, Font_id::SANS, size, size + 3.0f, {}, true });
                return true;
            }
        }
        return false;
    }

    bool table(
        const mark2haru::Table_block& table,
        const std::vector<float>&    widths_mm,
        float                        size = 10.0f,
        bool                         right_align_last = false)
    {
        mark2haru::Table_columns columns;
        columns.column_count = static_cast<int>(widths_mm.size());
        columns.valid        = true;
        for (float width : widths_mm) {
            columns.widths_pt.push_back(mm_to_pt(width));
        }
        mark2haru::table_style_t style;
        style.text_size_pt    = size;
        style.text_leading_pt = size + 4.0;
        style.cell_padding_pt = k_cell_padding_pt;
        style.header_fill     = { m_banner.r, m_banner.g, m_banner.b };

        auto append_row = [&](int index) {
            auto row = mark2haru::layout_table_row(
                table, index, columns, mm_to_pt(k_left_mm), mm_to_pt(m_y),
                style, *m_measurement.context());
            if (right_align_last) {
                const double right = mm_to_pt(k_left_mm + k_width_mm) - style.cell_padding_pt;
                const double left  = right - columns.widths_pt.back() + style.cell_padding_pt;
                // The amount cells contain plain numeric lines. Align the actual
                // table spans at the amount column's right edge using the same
                // font metrics that laid them out, including wrapped lines.
                std::map<double, double> line_ends;
                for (const auto& element : row.elements) {
                    const auto* span = std::get_if<mark2haru::Table_text_span>(&element);
                    if (span && span->x_pt >= left) {
                        const double end = span->x_pt + m_measurement.context()->measure_text_width(
                            span->font, span->text, span->size_pt);
                        line_ends[span->y_pt] = std::max(line_ends[span->y_pt], end);
                    }
                }
                for (auto& element : row.elements) {
                    auto* span = std::get_if<mark2haru::Table_text_span>(&element);
                    if (span && span->x_pt >= left) {
                        span->x_pt += right - line_ends.at(span->y_pt);
                    }
                }
            }
            append_mark2haru_table_elements(row, elements(), false);
            m_y += pt_to_mm(row.height_pt);
        };

        // Keep the header with its first row and apply the same alignment
        // whenever it is repeated on a continuation page.
        const auto row_height = [&](int index) {
            return pt_to_mm(mark2haru::measure_table_row_height(
                table, index, columns, style, *m_measurement.context()));
        };
        const int first_row       = table.has_header ? 1 : 0;
        const float header_height = table.has_header ? row_height(0) : 0.0f;
        for (int index = first_row; index < static_cast<int>(table.rows.size()); ++index) {
            const auto height = row_height(index);
            if (height + header_height > k_page_bottom_mm - 25.0f) {
                return false;
            }
            const bool first     = index == first_row;
            const bool next_page = m_y + height + (first ? header_height : 0.0f) > k_page_bottom_mm;
            if (next_page) {
                new_page();
            }
            if (table.has_header && (first || next_page)) {
                append_row(0);
            }
            append_row(index);
        }
        return true;
    }

    void rule()
    {
        reserve(3.0f);
        elements().push_back(line_segment_t{ k_left_mm, m_y, k_left_mm + k_width_mm, m_y, 0.5f, m_rule });
        m_y += 3.0f;
    }

    Document finish()
    {
        for (size_t index = 0; index < m_document.pages.size(); ++index) {
            m_document.pages[index].elements.push_back(Text_block{
                k_left_mm, 285.0f, k_width_mm,
                std::to_string(index + 1) + " / " + std::to_string(m_document.pages.size()),
                Font_id::SANS, 8.0f });
        }
        return std::move(m_document);
    }

    std::vector<Page_element>& elements() { return m_document.pages.back().elements; }
    float& y() { return m_y; }

private:
    const Pdf_measurement& m_measurement;
    color_t                m_banner;
    color_t                m_rule;
    Document               m_document;
    float                  m_y = 25.0f;
};

} // namespace

Generation_result generate_invoice_pdf(const Invoice_request& request)
{
    if (request.input_path.empty() || request.template_path.empty() ||
        request.output_path.empty() || request.receipt_path.empty())
    {
        return failure("Invoice generation requires input, template, PDF and receipt paths.");
    }
    QByteArray input_bytes;
    QByteArray template_bytes;
    QJsonObject input;
    QJsonObject invoice_template;
    std::string error;
    if (!read_json(request.input_path, input_bytes, input, error) ||
        !read_json(request.template_path, template_bytes, invoice_template, error))
    {
        return failure(error);
    }
    if (invoice_template.value("version") != QJsonValue(1)) {
        return failure("Unsupported invoice template version.");
    }
    const QJsonObject seller = invoice_template.value("seller").toObject();
    Invoice_document content;
    if (!read_invoice_document(input, seller, request, content, error)) {
        return failure(error);
    }
    auto money = [&](qint64 amount) {
        return invoice_money(amount, content.currency, content.currency_minor_digits);
    };
    color_t banner = { 0.92f, 0.92f, 0.92f };
    color_t rule   = { 0.35f, 0.35f, 0.35f };
    if (!color(invoice_template, "banner_color", banner) || !color(invoice_template, "rule_color", rule)) {
        return failure("Template colors must use #RRGGBB notation.");
    }
    const auto logo_value = invoice_template.value("logo_image");
    const auto logo       = logo_value.toString();
    if ((!logo_value.isUndefined() && !logo_value.isString()) || !valid_invoice_text(logo) ||
        !is_valid_profile_image_name(logo.toStdString()))
    {
        return failure("Template logo must be a relative PNG path within its directory.");
    }
    std::string logo_path;
    float logo_height = 0.0f;
    float logo_width  = 0.0f;
    if (!logo.isEmpty()) {
        logo_path = QFileInfo(QString::fromStdString(request.template_path)).absoluteDir().filePath(logo).toStdString();
        const auto dimensions = measure_png(logo_path);
        if (!dimensions.valid) {
            return failure("Cannot read the template PNG logo.");
        }
        logo_height = std::min(18.0f, 65.0f * dimensions.height_px / dimensions.width_px);
        logo_width  = logo_height * dimensions.width_px / dimensions.height_px;
    }

    const Pdf_measurement measurement(default_font_family());
    if (!measurement.ready()) {
        return failure(measurement.error());
    }
    Invoice_layout layout(measurement, banner, rule);
    layout.elements().push_back(filled_rect_t{ 0, 0, 210.0f, 54.0f, banner });
    if (!logo_path.empty()) {
        layout.elements().push_back(Image_block{
            k_content_left_mm + k_content_width_mm - logo_width, 51.0f - logo_height, logo_width, logo_path });
    }
    else
    if (!layout.seller_banner(text(seller, "company_name"))) {
        return failure("The seller name is too long for the invoice banner.");
    }
    const QString seller_block = text(seller, "company_name") + "\n" +
        text(seller, "registered_address") + "\nVAT: " + text(seller, "vat_number") +
        "\nCompany number: " + text(seller, "company_number");
    using mark2haru::Inline_style;
    using mark2haru::Table_block;
    using mark2haru::Table_cell;
    using mark2haru::Table_row;
    auto cell = [](const QString& value, Inline_style style = Inline_style::NORMAL) {
        return Table_cell{ { { display_text(value), style } } };
    };
    const std::string table_error = "Invoice table row is too tall for an A4 page; shorten its text.";

    layout.y() = 59.0f;
    const Table_block seller_table{ { Table_row{ { cell(""), cell(seller_block) } } }, false };
    if (!layout.table(seller_table, { 95.0f, 65.0f }, 8.5f, true)) {
        return failure(table_error);
    }
    layout.elements().push_back(Text_block{
        k_left_mm, 82.0f, 100.0f, content.credit ? "CREDIT NOTE" : "INVOICE", Font_id::SANS, 20.0f });

    layout.y() = std::max(104.0f, layout.y() + 12.0f);
    const Table_block metadata{
        {
            Table_row{ { cell("BILL TO", Inline_style::BOLD), cell(""), cell(content.credit ? "CREDIT NOTE NUMBER" : "INVOICE NUMBER", Inline_style::BOLD) } },
            Table_row{ {
                cell(content.buyer), cell(""), cell(content.metadata),
            } },
        },
        false,
    };
    if (!layout.table(metadata, { 85.0f, 20.0f, 55.0f }, 9.0f)) {
        return failure(table_error);
    }
    layout.y() += 12.0f;

    // Keep an amount and its currency together. A line break in the numeric
    // column would shift all subsequent amounts away from their tax labels.
    const auto amount_width = [&](qint64 value, Font_id font = Font_id::SANS) {
        const auto metrics = measurement.measure_text(
            money(value).toStdString(), font, 9.0f, 0.0f, 0.0f, false);
        return std::ceil(pt_to_mm(metrics.width_pt + 2.0f * k_cell_padding_pt));
    };
    float amount_width_mm = std::max({
        35.0f, amount_width(content.net_minor), amount_width(content.gross_minor, Font_id::SANS_BOLD) });
    for (const auto& tax : content.taxes) {
        amount_width_mm = std::max(amount_width_mm, amount_width(tax.amount_minor));
    }
    Table_block items{ { Table_row{ { cell("DESCRIPTION"), cell("AMOUNT") } } }, true };
    for (const auto& item : content.items) {
        amount_width_mm = std::max(amount_width_mm, amount_width(item.net_minor));
        const auto value         = display_text(item.description);
        const auto first_newline = std::min(value.find('\n'), value.size());
        const Table_cell description{ {
            { value.substr(0, first_newline), Inline_style::BOLD   },
            { value.substr(first_newline),    Inline_style::NORMAL },
        } };
        items.rows.push_back(Table_row{ { description, cell(money(item.net_minor)) } });
    }
    if (!layout.table(items, { k_width_mm - amount_width_mm, amount_width_mm }, 9.0f, true)) {
        return failure(table_error);
    }
    layout.y() += 15.0f;
    layout.rule();
    layout.y() += 3.0f;
    const Table_cell payment{ {
        { (content.payment_heading + "\n\n").toStdString(), Inline_style::BOLD },
        { display_text(content.payment_details), Inline_style::NORMAL },
    } };
    QString labels = "Subtotal\n\n";
    QString amounts = money(content.net_minor) + "\n\n";
    for (const auto& tax : content.taxes) {
        const auto wrapped = measurement.wrap_text(
            display_text(tax.label), Font_id::SANS, 9.0f,
            35.0f - 2.0f * k_cell_padding_pt / k_pts_per_mm);
        labels += tax.label + "\n\n";
        amounts += money(tax.amount_minor) + QString(static_cast<qsizetype>(wrapped.size()) + 1, '\n');
    }
    const Table_cell total_labels{ {
        { display_text(labels), Inline_style::NORMAL },
        { content.credit ? "TOTAL CREDIT" : "TOTAL", Inline_style::BOLD },
    } };
    const Table_cell total_amounts{ {
        { amounts.toStdString(), Inline_style::NORMAL },
        { money(content.gross_minor).toStdString(), Inline_style::BOLD },
    } };
    const Table_block payment_and_totals{ { Table_row{ { payment, total_labels, total_amounts } } }, false };
    const auto payment_width_mm = k_width_mm - 35.0f - amount_width_mm;
    if (!layout.table(payment_and_totals, { payment_width_mm, 35.0f, amount_width_mm }, 9.0f, true)) {
        return failure(table_error);
    }
    layout.y() += 5.0f;
    for (const auto& note : content.notes) {
        layout.paragraph(note, 8.0f);
    }
    layout.paragraph("Order reference: " + text(input, "order_id"), 8.0f);
    const Document document = layout.finish();

    const QFileInfo pdf_info(QString::fromStdString(request.output_path));
    const QFileInfo receipt_info(QString::fromStdString(request.receipt_path));
    const QString pdf_path     = pdf_info.absoluteFilePath();
    const QString receipt_path = receipt_info.absoluteFilePath();
    if (pdf_path.compare(receipt_path, Qt::CaseInsensitive) == 0) {
        return failure("PDF and receipt paths must be different.");
    }
    // Both targets use the same exclusion/publication primitives as letters.
    // Lock in path order so concurrent requests cannot invert the two locks.
    std::vector<QString> paths{ pdf_path, receipt_path };
    std::sort(paths.begin(), paths.end());
    std::vector<std::unique_ptr<QLockFile>> locks;
    for (const auto& path : paths) {
        const QFileInfo info(path);
        QDir directory = info.absoluteDir();
        if (!directory.exists() && !directory.mkpath(".")) {
            return failure("Cannot create invoice output directory.");
        }
        auto lock = std::make_unique<QLockFile>(directory.filePath("." + info.fileName() + ".lock"));
        lock->setStaleLockTime(0);
        if (!lock->tryLock(30000)) {
            if (lock->error() != QLockFile::LockFailedError) {
                return failure("Could not create or access the invoice output lock file.");
            }
            return failure("Another briefutil run is writing an invoice output.");
        }
        locks.push_back(std::move(lock));
        if (QFileInfo::exists(path)) {
            return failure("Invoice PDF or receipt already exists; choose new output paths.");
        }
    }
    Owned_staging_slot pdf_staging;
    Owned_staging_slot receipt_staging;
    if (!pdf_staging.open(pdf_info.absoluteDir(), pdf_info.fileName(), &error) ||
        !receipt_staging.open(receipt_info.absoluteDir(), receipt_info.fileName(), &error))
    {
        return failure(error);
    }
    const auto rendered = render_pdf(
        document, pdf_staging.staged_path().toStdString(), measurement,
        default_localization(), Render_policy::REQUIRE_EXACT_CONTENT);
    if (!rendered.ok) {
        return failure(rendered.message.empty() ? rendered.detail : rendered.message);
    }
    QFile pdf(pdf_staging.staged_path());
    if (!pdf.open(QIODevice::ReadOnly)) {
        return failure("Cannot read rendered invoice PDF.");
    }
    QCryptographicHash pdf_hash(QCryptographicHash::Sha256);
    if (!pdf_hash.addData(&pdf)) {
        return failure("Cannot hash rendered invoice PDF.");
    }
    pdf.close();
    QJsonObject receipt{
        { "version",         1 },
        { "order_id",        input.value("order_id") },
        { "input_sha256",    digest(input_bytes) },
        { "invoice_number",  content.number },
        { "invoice_date",    content.date },
        { "pdf_sha256",      QString::fromLatin1(pdf_hash.result().toHex()) },
        { "template_sha256", digest(template_bytes) },
        { "seller",          seller },
    };
    if (content.version == 2) {
        receipt.remove("invoice_number");
        receipt.remove("invoice_date");
        receipt.insert("version", 2);
        for (const char* field : { "document_id", "kind", "number", "date" }) {
            receipt.insert(field, input.value(field));
        }
    }
    QFile receipt_file(receipt_staging.staged_path());
    const QByteArray receipt_bytes = QJsonDocument(receipt).toJson(QJsonDocument::Indented);
    if (!receipt_file.open(QIODevice::WriteOnly) || receipt_file.write(receipt_bytes) != receipt_bytes.size()) {
        return failure("Cannot stage invoice receipt.");
    }
    if (!receipt_file.flush()) {
        return failure("Cannot flush invoice receipt.");
    }
    receipt_file.close();
    if (publish_staged_file(pdf_staging.staged_path(), pdf_path, false, &error) != Publish_outcome::PUBLISHED) {
        return failure("Cannot publish invoice PDF: " + error);
    }
    if (publish_staged_file(receipt_staging.staged_path(), receipt_path, false, &error) != Publish_outcome::PUBLISHED) {
        return failure("PDF was saved, but its receipt could not be published. Keep the PDF and regenerate to new paths: " + error);
    }
    Generation_result result;
    result.ok          = true;
    result.code        = Generation_result_code::OK;
    result.output_path = pdf_path.toStdString();
    return result;
}

} // namespace briefutil
