// src/core/ReportColumns.h - the column names the per-file plan tables carry, in
// one place so the report a job writes and the grid that lists those same files
// cannot drift apart.
//
// A plan tab shows two tables over its lifetime: the report of the run that found
// the files (a dry run stages nothing, so the grid keeps the report) and the
// staged actions that run wrote on the next press. When both tables describe the
// same rows - the quarantine job and the junk crawl both propose one quarantine per
// file - they have to be the same table, or the header row changes underneath the
// user the moment they press the button. That drift was 0.19's complaint: the
// Quarantine tab read `action | file | to | why` and then, after Quarantine Files,
// `id | file_path | size | media_type | reason | action | quarantine_reason | to`.
//
// The names here are what the CSV and JSON reports carry, and they stay stable
// because the reports are read by hand and compared between runs. The GUI turns
// them into the words it draws - see gui/ColumnTitles.h.
#pragma once

#include <string>
#include <vector>

namespace mo {

// One file on its way to the quarantine folder, whether a quarantine rule or the
// junk crawl decided it: what it is, what it is worth, why it is going, and where.
//
// There is deliberately no separate `reason` column beside `quarantine_reason`.
// The two said nearly the same thing - the short label of the rule that fired next
// to the label of the folder it lands in - and neither was the explanation. The
// whole finding now sits in `quarantine_reason`: the rule, and what it saw. The
// folder label is not repeated there, because `to` is the folder.
inline const std::vector<std::wstring>& quarantinedFileColumns() {
    static const std::vector<std::wstring> cols = {
        L"id",                 // media_files.id, so a row can be traced across runs
        L"file_path",
        L"size",               // bytes, as the inventory recorded them
        L"media_type",         // TV | MOVIE | UNKNOWN
        L"action",             // "quarantine"
        L"quarantine_reason",  // the finding: which rule, and what it saw
        L"to",                 // the folder the file lands in
    };
    return cols;
}

// The number of cells every row of that table must have. A job that pushes a row
// with the wrong width shifts its columns by one, which is invisible in the grid
// and obvious in the CSV.
inline size_t quarantinedFileColumnCount() { return quarantinedFileColumns().size(); }

} // namespace mo
