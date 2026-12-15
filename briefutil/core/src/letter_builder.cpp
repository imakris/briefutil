#include "briefutil/letter_builder.h"
#include "briefutil/localization.h"
#include "briefutil/pdf_measurement.h"
#include "briefutil/pdf_renderer.h"
#include "pdf_mark2haru_support.h"
#include "rich_text_layout.h"

#include <mark2haru/markdown.h>

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <utility>


static constexpr color_t k_black                = { 0, 0, 0 };
static constexpr float   k_return_rule_width_pt = 0.5f;


// ============================================================================
// Helpers
// ============================================================================

static void add_fold_marks(Page& page, const letter_layout_spec_t& layout)
{
    page.elements.push_back(line_segment_t{
        layout.mark_x_mm, layout.fold1_y_mm, layout.mark_x_mm + layout.fold_len_mm, layout.fold1_y_mm, 0.5f, k_black
    });
    page.elements.push_back(line_segment_t{
        layout.mark_x_mm, layout.fold2_y_mm, layout.mark_x_mm + layout.fold_len_mm, layout.fold2_y_mm, 0.5f, k_black
    });
    page.elements.push_back(line_segment_t{
        layout.mark_x_mm, layout.punch_y_mm, layout.mark_x_mm + layout.punch_len_mm, layout.punch_y_mm, 0.5f, k_black
    });
}

// Build the sender block text from profile lines + email.
static std::string build_sender_text(const Sender_profile& profile)
{
    std::string text;
    for (size_t i = 0; i < profile.sender_lines.size(); ++i) {
        if (i != 0) {
            text += '\n';
        }
        text += profile.sender_lines[i];
    }
    if (!profile.email.empty()) {
        text += "\n\n";
        text += profile.email;
    }
    return text;
}

// Keep explicit spacing when the text already fits its column. If it needs
// reflow, measure and draw using the same wrap policy.
static text_metrics_t fit_text_block(Text_block& block, const Pdf_measurement& measurement)
{
    block.text = normalize_line_endings(std::move(block.text));
    std::replace(block.text.begin(), block.text.end(), '\t', ' ');
    if (!block.wrap) {
        const auto unwrapped = measurement.measure_text(
            block.text, block.font, block.size_pt, block.leading_pt, block.width_mm, false);
        if (unwrapped.width_pt <= mm_to_pt(block.width_mm)) {
            return unwrapped;
        }
        block.wrap = true;
    }
    return measurement.measure_text(
        block.text, block.font, block.size_pt, block.leading_pt, block.width_mm, true);
}

static float footer_block_height_mm(
    const Sender_profile&          profile,
    const typography_config_t&     typo,
    const letter_layout_spec_t&    layout,
    float                          body_width_mm,
    const Pdf_measurement&         measurement,
    bool                           include_page_number)
{
    float height_mm = 0.0f;
    if (include_page_number) {
        height_mm += pt_to_mm(typo.footer_size_pt);
    }

    if (profile.style != Profile_style::COMMERCIAL ||
        profile.footer_lines.empty())
    {
        return height_mm;
    }

    if (height_mm > 0.0f) {
        height_mm += layout.footer_line_gap_mm;
    }

    for (std::size_t i = 0; i < profile.footer_lines.size(); ++i) {
        const auto footer_metrics = measurement.measure_text(
            normalize_line_endings(profile.footer_lines[i]),
            Font_id::SANS,
            typo.footer_text_size_pt,
            typo.footer_text_size_pt,
            body_width_mm,
            true);
        height_mm += pt_to_mm(footer_metrics.height_pt);
        if (i + 1 < profile.footer_lines.size()) {
            height_mm += 1.0f;
        }
    }
    return height_mm;
}

static float footer_top_y_mm(
    const Sender_profile&          profile,
    const typography_config_t&     typo,
    const letter_layout_spec_t&    layout,
    float                          body_width_mm,
    const Pdf_measurement&         measurement,
    bool                           include_page_number)
{
    return
        layout.page_height_mm   -
        layout.footer_margin_mm -
        footer_block_height_mm(profile, typo, layout, body_width_mm, measurement, include_page_number);
}


// ============================================================================
// Letter builder
// ============================================================================

Build_letter_result build_letter(
    const Sender_profile&          profile,
    const Letter_input&            input,
    const std::string&             profile_dir,
    const Theme_config&            theme,
    const letter_layout_spec_t&    layout,
    const Localization&            loc)
{
    const auto typo          = scaled_typography(theme.typo);
    float      body_width_mm = layout.page_width_mm - layout.margin_left_mm - layout.margin_right_mm;

    Document doc;
    doc.page_width_mm  = layout.page_width_mm;
    doc.page_height_mm = layout.page_height_mm;

    // One load of the font family for the whole letter. It is handed back in
    // the result so the renderer draws with the metrics that placed the text.
    auto measurement = std::make_shared<const Pdf_measurement>(theme.fonts);
    if (!measurement->ready()) {
        return { {}, measurement->error(), nullptr };
    }

    Text_block sender{
        layout.sender_x_mm, layout.sender_y_mm, layout.sender_w_mm,
        build_sender_text(profile), Font_id::SANS, typo.sender_size_pt, typo.sender_lead_pt
    };
    const auto sender_metrics = fit_text_block(sender, *measurement);
    const float sender_end_mm = sender.y_mm + pt_to_mm(sender_metrics.line_count * sender.leading_pt);
    Text_block date{
        layout.sender_x_mm, std::max(layout.date_y_mm, sender_end_mm), layout.sender_w_mm,
        input.date, Font_id::SANS, typo.date_size_pt, typo.sender_lead_pt
    };
    const auto date_metrics = fit_text_block(date, *measurement);

    Text_block address{
        layout.address_text_x_mm, layout.return_y_mm, layout.address_text_w_mm,
        profile.return_address_line, Font_id::SANS, typo.return_size_pt,
        typo.return_size_pt * 1.2f, layout.footer_color
    };
    const auto address_metrics    = fit_text_block(address, *measurement);
    const float return_rule_x2_mm = address.x_mm + pt_to_mm(address_metrics.width_pt);
    // The measured height ends at the final baseline. Leave the descenders
    // clear of the top edge of the stroke, which is centered on rule_y_mm.
    const auto& face = measurement->context()->font_face(mark2haru_font_for(address.font));
    if (face.units_per_em() == 0) {
        return { {}, loc.error_pdf_create_failed };
    }
    const float descent_pt = address.size_pt * std::abs(face.descent()) / face.units_per_em();
    const float height_mm  = pt_to_mm(address_metrics.height_pt + descent_pt + k_return_rule_width_pt * 0.5f);
    float rule_y_mm        = layout.return_rule_y_mm;
    // Keep the recipient in the envelope window whenever the return address
    // can grow upwards without reaching the letterhead.
    if (address.y_mm + height_mm > rule_y_mm) {
        address.y_mm = std::max(layout.sender_y_mm, rule_y_mm - height_mm);
        rule_y_mm    = std::max(rule_y_mm, address.y_mm + height_mm);
    }
    Text_block recipient{
        layout.address_text_x_mm, layout.recip_y_mm + (rule_y_mm - layout.return_rule_y_mm),
        layout.address_text_w_mm, input.recipient, Font_id::SANS, typo.recip_size_pt, typo.recip_lead_pt
    };
    const auto recipient_metrics = fit_text_block(recipient, *measurement);
    const float info_bottom_mm   = std::max({
        layout.sender_y_mm + layout.info_block_min_h_mm,
        date.y_mm          + pt_to_mm(date_metrics.height_pt),
        recipient.y_mm     + pt_to_mm(recipient_metrics.height_pt)
    });

    const float lead_mm = pt_to_mm(typo.body_lead_pt);
    Text_block subject{
        layout.margin_left_mm, info_bottom_mm + layout.subject_gap_mm, body_width_mm,
        input.subject, Font_id::SANS_BOLD, typo.body_size_pt, typo.body_lead_pt, k_black, true
    };
    const bool has_subject = !subject.text.empty();
    float header_bottom_mm = info_bottom_mm;
    float body_y_mm        = subject.y_mm;
    if (has_subject) {
        const auto metrics = fit_text_block(subject, *measurement);
        header_bottom_mm   = subject.y_mm + pt_to_mm(metrics.height_pt);
        body_y_mm         += std::max(layout.subject_to_body_mm, lead_mm)
            + pt_to_mm((metrics.line_count - 1) * typo.body_lead_pt);
    }

    // Measure the entire closing relative to the end of the body. The same
    // offsets drive both page selection and placement on the selected page.
    Text_block closing{
        layout.margin_left_mm, layout.closing_skip_baselines * lead_mm, body_width_mm,
        profile.closing_phrase.empty() ? loc.closing : profile.closing_phrase,
        Font_id::SANS, typo.body_size_pt, typo.body_lead_pt
    };
    const auto closing_metrics = fit_text_block(closing, *measurement);
    const float signature_y_mm = closing.y_mm + closing_metrics.line_count * lead_mm
        + layout.closing_after_pad_mm;

    float sig_height_mm = 0;
    std::string sig_path;
    if (!profile.signature_image.empty()) {
        sig_path = profile_dir + "/" + profile.signature_image;
        // Use the real PNG aspect ratio when available so the closing-fit
        // estimate matches what the renderer will actually draw.
        auto sig_dims = measure_png(sig_path);
        float aspect = (sig_dims.valid && sig_dims.width_px > 0)
            ? (sig_dims.height_px / sig_dims.width_px)
            : layout.sig_default_aspect;
        sig_height_mm = layout.sig_width_mm * aspect;
    }
    const float signature_pad_mm = sig_path.empty() ? 0.0f : layout.signature_after_pad_mm;
    Text_block signer{
        layout.margin_left_mm, signature_y_mm + sig_height_mm + signature_pad_mm, body_width_mm,
        profile.signer_name, Font_id::SANS, typo.body_size_pt, typo.body_lead_pt
    };
    const auto signer_metrics = fit_text_block(signer, *measurement);
    float closing_end_mm      = signer.y_mm + pt_to_mm(signer_metrics.height_pt);
    Text_block title{
        layout.margin_left_mm, signer.y_mm + signer_metrics.line_count * lead_mm, body_width_mm,
        profile.signer_title, Font_id::SANS, typo.body_size_pt, typo.body_lead_pt
    };
    const bool has_signer_title =
        !profile.signer_title.empty() && profile.signer_title != profile.signer_name;
    if (has_signer_title) {
        closing_end_mm = title.y_mm + pt_to_mm(fit_text_block(title, *measurement).height_pt);
    }
    // The layout's reserve includes the gaps already placed above.
    const float remaining_pad_mm = std::max(
        0.0f, layout.closing_extra_room_mm - layout.closing_after_pad_mm - signature_pad_mm);
    const float total_closing_mm = closing_end_mm + remaining_pad_mm;

    // Parse and lay out the body using the markdown-aware layout engine
    auto body_blocks = mark2haru::parse_markdown(normalize_line_endings(input.body));

    Layout_params lp{ *measurement };
    lp.left_mm     = layout.margin_left_mm;
    lp.width_mm    = body_width_mm;
    lp.body_color  = k_black;
    lp.profile_dir = profile_dir;
    lp.typo        = typo;
    lp.loc         = loc;

    auto make_body_layout = [&](bool include_page_number) {
        const float page_bottom = footer_top_y_mm(
            profile,
            typo,
            layout,
            body_width_mm,
            *measurement,
            include_page_number) - layout.page_bottom_buffer_mm;
        if (header_bottom_mm > page_bottom) {
            return Layout_result{ {}, 0, loc.error_pdf_create_failed };
        }
        auto result = layout_body(
            body_blocks,
            lp,
            body_y_mm,
            page_bottom,
            layout.cont_top_mm,
            page_bottom);
        if (!result.error.empty()) {
            return result;
        }

        if (result.last_page_used_mm + total_closing_mm > page_bottom) {
            if (layout.cont_top_mm + closing_end_mm > page_bottom) {
                result.error = loc.error_closing_does_not_fit;
                return result;
            }
            result.pages.push_back({});
            result.last_page_used_mm = layout.cont_top_mm;
        }
        return result;
    };

    auto body_layout = make_body_layout(false);

    if (!body_layout.error.empty()) {
        return { {}, body_layout.error };
    }

    if (body_layout.pages.size() > 1) {
        body_layout = make_body_layout(true);
        if (!body_layout.error.empty()) {
            return { {}, body_layout.error };
        }
    }

    int total_pages = (int)body_layout.pages.size();

    // Build pages
    for (int pi = 0; pi < total_pages; pi++) {
        Page page;
        add_fold_marks(page, layout);

        if (pi == 0) {
            // -- First page: header elements --
            bool commercial = (profile.style == Profile_style::COMMERCIAL);

            if (commercial && !profile.logo_image.empty()) {
                auto logo_path = profile_dir + "/" + profile.logo_image;
                auto logo_dims = measure_png(logo_path);
                if (logo_dims.valid && logo_dims.width_px > 0) {
                    page.elements.push_back(line_segment_t{
                        layout.top_rule_x1_mm, layout.top_rule_y_mm,
                        layout.company_x_mm + layout.company_w_mm, layout.top_rule_y_mm,
                        layout.top_rule_width_pt, profile.top_rule_color
                    });

                    float logo_w = layout.company_w_mm;
                    float aspect = logo_dims.height_px / logo_dims.width_px;
                    float logo_h = logo_w * aspect;
                    float max_h  = layout.top_rule_y_mm - layout.logo_rule_gap_mm - layout.logo_top_mm;
                    if (max_h > 0 && logo_h > max_h) {
                        float scale = max_h / logo_h;
                        logo_w *= scale;
                        logo_h = max_h;
                    }
                    float logo_x = layout.company_x_mm + (layout.company_w_mm - logo_w) / 2;
                    float logo_y = layout.top_rule_y_mm - layout.logo_rule_gap_mm - logo_h;

                    page.elements.push_back(Image_block{
                        logo_x, logo_y, logo_w, logo_path
                    });
                }
            }

            page.elements.push_back(std::move(sender));
            page.elements.push_back(std::move(address));
            page.elements.push_back(line_segment_t{
                layout.address_text_x_mm, rule_y_mm, return_rule_x2_mm, rule_y_mm,
                k_return_rule_width_pt, k_black
            });
            page.elements.push_back(std::move(recipient));
            page.elements.push_back(std::move(date));
            if (has_subject) {
                page.elements.push_back(std::move(subject));
            }
        }

        // -- Body elements from the layout engine --
        for (auto& elem : body_layout.pages[pi]) {
            page.elements.push_back(std::move(elem));
        }

        // -- Closing (on last page) --
        bool is_last_page = (pi == total_pages - 1);
        if (is_last_page) {
            const float body_end_mm = body_layout.last_page_used_mm;
            closing.y_mm += body_end_mm;
            page.elements.push_back(std::move(closing));
            if (!sig_path.empty()) {
                page.elements.push_back(Image_block{
                    layout.margin_left_mm, body_end_mm + signature_y_mm, layout.sig_width_mm, sig_path
                });
            }
            signer.y_mm += body_end_mm;
            page.elements.push_back(std::move(signer));
            if (has_signer_title) {
                title.y_mm += body_end_mm;
                page.elements.push_back(std::move(title));
            }
        }

        // -- Footer --
        const bool include_page_number = total_pages > 1;
        float footer_y = footer_top_y_mm(
            profile,
            typo,
            layout,
            body_width_mm,
            *measurement,
            include_page_number);

        // Page number (only on multi-page)
        if (include_page_number) {
            std::string page_num = format_page_number(loc.page_number_format,
                pi + 1, total_pages);
            auto page_num_metrics = measurement->measure_text(
                page_num,
                Font_id::SANS,
                typo.footer_size_pt,
                0,
                body_width_mm,
                false);
            const float page_num_width_mm = pt_to_mm(page_num_metrics.width_pt);
            float page_num_x = layout.page_width_mm - layout.margin_right_mm
                - page_num_width_mm;
            page.elements.push_back(Text_block{
                page_num_x, footer_y, page_num_width_mm,
                page_num,
                Font_id::SANS, typo.footer_size_pt, 0,
                k_black, false
            });
            footer_y += pt_to_mm(typo.footer_size_pt) + layout.footer_line_gap_mm;
        }

        // Commercial footer lines (on every page)
        if (profile.style == Profile_style::COMMERCIAL) {
            for (const auto& raw : profile.footer_lines) {
                const auto fl = normalize_line_endings(raw);
                const auto footer_metrics = measurement->measure_text(
                    fl,
                    Font_id::SANS,
                    typo.footer_text_size_pt,
                    typo.footer_text_size_pt,
                    body_width_mm,
                    true);
                page.elements.push_back(Text_block{
                    layout.margin_left_mm, footer_y, body_width_mm,
                    fl,
                    Font_id::SANS, typo.footer_text_size_pt,
                    typo.footer_text_size_pt,
                    layout.footer_color, true
                });
                footer_y += pt_to_mm(footer_metrics.height_pt) + 1.0f;
            }
        }

        doc.pages.push_back(std::move(page));
    }

    return { std::move(doc), "", std::move(measurement) };
}


Render_result generate_letter_pdf(
    const Sender_profile&          profile,
    const Letter_input&            input,
    const std::string&             profile_dir,
    const std::string&             output_path,
    const Theme_config&            theme,
    const letter_layout_spec_t&    layout,
    const Localization&            loc)
{
    auto br = build_letter(profile, input, profile_dir, theme, layout, loc);
    if (!br.error.empty()) {
        return { false, "", br.error, "" };
    }
    return render_pdf(br.doc, output_path, *br.measurement, loc);
}
