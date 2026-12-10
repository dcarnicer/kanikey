#pragma once
// The review session: queue, answer feedback, detail card and summary.
#include <cstdint>
#include <memory>

#include "app/AppState.h"
#include "wk/ReviewQueue.h"
#include "wk/ReviewResponse.h"
#include "wk/Types.h"

namespace kk::app {

// REV-08: R2/R3 as the current settings describe them, plus the account's
// current level for "Current level first". Used by startReview()/runBatch().
kk::ReviewOrderStrategy reviewOrderStrategy();
bool reviewTypeOrderEnabled();
uint8_t currentReviewLevel();

const kk::Subject* subjectById(uint32_t id);
// MEM-22: the detail-only fields of `s` (mnemonics, parts of speech, context
// sentences, related ids). Resident ones are returned as they are; a review
// batch loaded from the card has none, so they are read from the batch file's
// offset table, then the subject catalog, then fetched when Wi-Fi is up. The last
// loaded detail is kept for the open card; releaseSubjectDetail() frees it.
// Never null: an unavailable detail is the empty one.
std::shared_ptr<const kk::SubjectDetail> subjectDetailFor(const kk::Subject& s);
void releaseSubjectDetail();
int detailPageCount(const kk::Subject& s);
void showReview();
void showReviewDetail();
void reviewDetailKey(const tgc::KeyEvent& e);
void showReviewSummary();
void reviewSummaryKey(const tgc::KeyEvent& e);
void checkCurrent();
void advanceFeedback();
bool reviewAutoAdvance(uint32_t now);
// send=false ends the session without submitting pending reviews (SPEED-06).
void endReview(bool send = true);
void startReview();
bool reviewKey(const tgc::KeyEvent& e);
void applyReviewUpdate(const kk::ReviewUpdate& update);

}  // namespace kk::app
