#pragma once

#include "briefutil/document_model.h"
#include "briefutil/letter_layout_spec.h"
#include "briefutil/localization.h"
#include "briefutil/pdf_measurement.h"
#include "briefutil/sender_profile.h"
#include "briefutil/typography_config.h"

#include <memory>
#include <string>


// ============================================================================
// Letter builder - converts sender profile + user input into a Document
// ============================================================================

struct Letter_input
{
    std::string    recipient; // multi-line
    std::string    subject;
    std::string    body;      // Markdown. Soft breaks in a paragraph reflow as spaces.
    std::string    date;      // pre-formatted date string
};

struct Build_letter_result
{
    Document       doc;
    std::string    error; // non-empty if generation failed

    // The font metrics the document was laid out against. render_pdf takes it
    // so the glyphs are drawn with the metrics that positioned them, and so a
    // letter loads its font family once rather than once per phase. Null when
    // error is set.
    std::shared_ptr<const Pdf_measurement>
                   measurement;
};

Build_letter_result build_letter(
    const Sender_profile&          profile,
    const Letter_input&            input,
    const std::string&             profile_dir,
    const Theme_config&            theme = default_theme(),
    const letter_layout_spec_t&    layout = din_5008_form_b(),
    const Localization&            loc = default_localization());

// Convenience: build + render in one call.
Render_result generate_letter_pdf(
    const Sender_profile&          profile,
    const Letter_input&            input,
    const std::string&             profile_dir,
    const std::string&             output_path,
    const Theme_config&            theme = default_theme(),
    const letter_layout_spec_t&    layout = din_5008_form_b(),
    const Localization&            loc = default_localization());
