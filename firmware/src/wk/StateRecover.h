#pragma once
// Which copy of a state file to use after a restart (STO-01). Pure: the caller
// checks the files and acts on the answer. No Arduino headers.
namespace kk {

enum class StateCopy : unsigned char { None, Tmp, Main, Bak };

// The journal is rewritten (compaction, v1 migration, a new file) by
// stateReplace: main -> .bak, then .tmp -> main. So main, when it exists, is
// the journal: a rewrite never leaves a partly written main, and the older
// main is never less complete than a rewrite of it. .tmp is used only when main
// is gone (a cut between the two renames), and .bak only when both are gone.
StateCopy journalRecoverChoice(bool mainPresent, bool tmpPresent, bool bakPresent);

}  // namespace kk
