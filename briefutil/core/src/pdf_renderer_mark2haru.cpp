#include "briefutil/pdf_renderer.h"
#include "briefutil/pdf_measurement.h"

#include "pdf_mark2haru_support.h"

#include <mark2haru/pdf_writer.h>
#include <mark2haru/png_image.h>
#include <mark2haru/utf8_decode.h>

#include <variant>


// ============================================================================
// mark2haru renderer
// ============================================================================

static float pt_x(float x_mm) { return mm_to_pt(x_mm); }
static float pt_y(float y_mm) { return mm_to_pt(y_mm); }

struct Render_context
{
    const Pdf_measurement& measurement;
    const Localization&    loc;
    Render_policy          policy;
};

static bool can_draw_text(
    const Render_context& ctx,
    mark2haru::Pdf_font   font,
    const std::string&    text)
{
    if (ctx.policy == Render_policy::ALLOW_SUBSTITUTIONS) {
        return true;
    }

    // The writer substitutes '?' when a glyph is missing. Check the actual
    // face and the final text after wrapping, just before sending it to the writer.
    const auto& face = ctx.measurement.context()->font_face(font);
    for (const auto codepoint : mark2haru::utf8::decode(text)) {
        if (face.glyph_for_codepoint(codepoint) == 0) {
            return false;
        }
    }
    return true;
}

static bool render(
    mark2haru::Pdf_writer&  writer,
    const Text_block&       tb,
    const Render_context&   ctx)
{
    std::vector<std::string> lines;
    if (tb.wrap) {
        lines = ctx.measurement.wrap_text(
            tb.text,
            tb.font,
            tb.size_pt,
            tb.width_mm);
    }
    else {
        lines = split_lines(tb.text);
    }

    if (lines.empty()) {
        return true;
    }

    float                    lead     = tb.leading_pt > 0 ? tb.leading_pt : tb.size_pt;
    float                    y_top_pt = pt_y(tb.y_mm);
    auto                     font     = mark2haru_font_for(tb.font);
    const mark2haru::color_t color    = { tb.color.r, tb.color.g, tb.color.b };

    for (size_t i = 0; i < lines.size(); ++i) {
        if (!can_draw_text(ctx, font, lines[i])) {
            return false;
        }
        writer.draw_text(
            pt_x(tb.x_mm),
            y_top_pt + static_cast<float>(i) * lead,
            tb.size_pt,
            font,
            lines[i],
            color);
    }
    return true;
}

static bool render(
    mark2haru::Pdf_writer&  writer,
    const Text_span&        ts,
    const Render_context&   ctx)
{
    auto font = mark2haru_font_for(ts.font);
    if (!can_draw_text(ctx, font, ts.text)) {
        return false;
    }
    writer.draw_text(
        pt_x(ts.x_mm),
        pt_y(ts.y_mm),
        ts.size_pt,
        font,
        ts.text,
        { ts.color.r, ts.color.g, ts.color.b });
    return true;
}

static bool render(
    mark2haru::Pdf_writer&  writer,
    const line_segment_t&   ls,
    const Render_context&)
{
    writer.stroke_line(
        pt_x(ls.x1_mm),
        pt_y(ls.y1_mm),
        pt_x(ls.x2_mm),
        pt_y(ls.y2_mm),
        { ls.color.r, ls.color.g, ls.color.b },
        ls.stroke_width_pt);
    return true;
}

static bool render(
    mark2haru::Pdf_writer&  writer,
    const filled_rect_t&    fr,
    const Render_context&)
{
    writer.fill_rect(
        pt_x(fr.x_mm),
        pt_y(fr.y_mm),
        mm_to_pt(fr.width_mm),
        mm_to_pt(fr.height_mm),
        { fr.color.r, fr.color.g, fr.color.b });
    return true;
}

static bool render(
    mark2haru::Pdf_writer&  writer,
    const Image_block&      ib,
    const Render_context&   ctx)
{
    auto image_path = qstring_to_path(QString::fromUtf8(ib.path.c_str()));

    mark2haru::Png_image image;
    if (!image.load_from_file(image_path)) {
        if (ctx.policy == Render_policy::REQUIRE_EXACT_CONTENT) {
            return false;
        }
        const std::string placeholder =
            format_image_not_found(ctx.loc.image_not_found_format, ib.path);
        writer.draw_text(
            pt_x(ib.x_mm),
            pt_y(ib.y_mm),
            8.0,
            mark2haru::Pdf_font::ITALIC,
            placeholder,
            { 0.6, 0.0, 0.0 });
        return true;
    }

    if (image.width_px() <= 0) {
        return false;
    }

    const float target_w = mm_to_pt(ib.width_mm);
    const float target_h = target_w * (float(image.height_px()) / float(image.width_px()));
    return writer.draw_png(pt_x(ib.x_mm), pt_y(ib.y_mm), target_w, target_h, image);
}

Render_result render_pdf(
    const Document&            doc,
    const std::string&         output_path,
    const Pdf_measurement&     measurement,
    const Localization&        loc,
    Render_policy              policy)
{
    if (!measurement.ready()) {
        return { false, "", loc.error_pdf_create_failed, measurement.error() };
    }

    mark2haru::Pdf_writer writer(
        mm_to_pt(doc.page_width_mm),
        mm_to_pt(doc.page_height_mm),
        measurement.context());
    if (!writer.fonts_loaded()) {
        return { false, "", loc.error_pdf_create_failed, writer.font_error() };
    }

    const Render_context ctx{ measurement, loc, policy };

    bool first_page = true;
    for (const auto& page_def : doc.pages) {
        if (!first_page) {
            writer.begin_page();
        }
        first_page = false;

        for (const auto& elem : page_def.elements) {
            bool ok = std::visit([&](const auto& e) {
                return render(writer, e, ctx);
            }, elem);
            if (!ok) {
                if (policy == Render_policy::REQUIRE_EXACT_CONTENT) {
                    const auto message = std::holds_alternative<Image_block>(elem)
                        ? "Cannot read the PNG image."
                        : "The PDF font cannot display all characters in the document.";
                    return { false, "", message, "" };
                }
                return { false, "", loc.error_pdf_create_failed, "mark2haru rendering failed." };
            }
        }
    }

    const QString output_qpath = QString::fromUtf8(output_path.c_str());
    if (!writer.save(qstring_to_path(output_qpath))) {
        return { false, "", loc.error_pdf_save_failed,
                 "mark2haru failed to save the PDF stream." };
    }

    return { true, output_path, "", "" };
}
