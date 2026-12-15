#pragma once

#include "briefutil/document_model.h"
#include <string>
#include <vector>


// ============================================================================
// Sender profile - data-driven letter configuration loaded from JSON
// ============================================================================

enum class Profile_style
{
    SIMPLE,
    COMMERCIAL,
};

struct Sender_profile
{
    std::string                id;
    Profile_style              style = Profile_style::SIMPLE;

    // Sender block (right side of header)
    std::vector<std::string>   sender_lines;    // e.g. {"Max Mustermann", "Musterstr. 6", ...}
    std::string                email;
    std::string                language = "en"; // controls built-in wording/date defaults

    // Return-address summary (small text above recipient)
    std::string                return_address_line; // e.g. "Max Mustermann • Musterstr. 6 • 12345 Musterstadt"

    // Closing
    std::string                closing_phrase;  // empty = use localized default
    std::string                signer_name;
    std::string                signature_image; // filename relative to profile directory

    // Commercial-only fields
    std::string                logo_image; // PNG filename relative to profile directory
    color_t                    top_rule_color = { 200/255.0f, 200/255.0f, 200/255.0f };
    std::vector<std::string>   footer_lines;
    std::string                signer_title;
};


// ============================================================================
// JSON loading
// ============================================================================

struct Profile_load_result
{
    bool           ok = false;
    Sender_profile profile;
    std::string    error;
    std::string    source_sha256 = {};
};

Profile_load_result load_sender_profile(
    const std::string&     json_path);

// On replacement a supplied revision must match the current file under the
// staging lock. Creation refuses any existing file. Success updates the revision.
bool save_sender_profile(
    const Sender_profile&  profile,
    const std::string&     json_path,
    std::string*           error            = nullptr,
    bool                   replace_existing = true,
    std::string*           source_sha256    = nullptr);
