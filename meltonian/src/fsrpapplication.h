/**
 * @file fsrpapplication.h
 * @brief Meltonian Viewer: character applications for RP sims.
 *
 * Most RP sims want a written character application, approved by their admins before the
 * character may play. This helps write one: a sim template lists the questions (with word
 * limits), a checklist shows what is missing, and the result goes out as a Word file with
 * the player's own pictures, as Discord-sized messages, or one answer at a time.
 *
 * Templates are plain text files in <RP Assist folder>/templates. Generic.txt is written
 * there on first use and documents the format.
 *
 * $LicenseInfo:firstyear=2026&license=viewerlgpl$
 * Meltonian Viewer additions.
 * $/LicenseInfo$
 */

#ifndef FS_RPAPPLICATION_H
#define FS_RPAPPLICATION_H

#include "llsd.h"

#include <string>
#include <vector>

namespace FSRPApp
{
    // Application states, in order. Stored as app["status"].
    const std::vector<std::string>& statuses();
    bool statusAllowsPlay(const LLSD& app);     // Approved, Active, or the sim needs no approval

    struct Field
    {
        std::string key;            // a Builder key (name, background...) or the template's own
        std::string label;          // the question as the sim words it
        std::string hint;
        bool        required = false;
        S32         min_words = 0;  // 0 = no limit
        S32         max_words = 0;
        bool        on_sheet = false;   // answered by the Builder sheet, not an extra answer
    };

    struct Template
    {
        std::string        name;
        std::string        file;    // template file name without .txt ("" = built in)
        std::string        apply_url;
        std::string        rules_url;
        S32                min_images = 0;
        std::vector<Field> fields;
    };

    struct Check
    {
        std::string key;            // field key, or "_images"
        std::string label;
        std::string state;          // OK, Missing, Too short (40/150)...
        S32         words = 0;
        bool        ok = true;
        bool        ai = false;     // drafted by the AI and not edited since
    };

    std::string              templatesDir();                       // created, with Generic.txt
    std::vector<std::string> listTemplates();                      // file names without .txt
    Template                 loadTemplate(const std::string& file); // "" or missing = Generic

    S32         wordCount(const std::string& text);
    std::string answerFor(const Field& f, const LLSD& sheet, const LLSD& app);
    std::vector<Check> checklist(const Template& t, const LLSD& sheet, const LLSD& app, S32& problems);

    // Discord messages, each under the 2,000 character limit, numbered when there are several.
    std::vector<std::string> discordParts(const Template& t, const LLSD& sheet, const LLSD& app, size_t limit = 1900);
    // Plain text of the whole application, CRLF line ends.
    std::string plainText(const Template& t, const LLSD& sheet, const LLSD& app);

    // Word document with the answers and the pictures (app["images"], files in image_dir).
    // The first picture goes under the name as the portrait, the rest in a Pictures section.
    void        writeDocx(const std::string& path, const Template& t, const LLSD& sheet, const LLSD& app,
                          const std::string& image_dir);  // throws std::runtime_error

    bool        imageSize(const std::string& path, S32& width, S32& height);   // PNG and JPEG
    bool        isSupportedImage(const std::string& path);                       // .png .jpg .jpeg
    std::string safeFileName(std::string name);
}

#endif // FS_RPAPPLICATION_H
