#ifndef DOLLY_AMIGA_WARNINGS_H
#define DOLLY_AMIGA_WARNINGS_H
#include "dolly_endpoint.h"
#include <exec/nodes.h>
#include <stddef.h>

struct Window;
typedef struct DollyWarning DollyWarning;
/* 1 acknowledges the item, 0 shows its updated details, -1 cancels review.
 * An action can append another item to the active review before returning 1. */
typedef int (*DollyWarningAction)(DollyWarning *warning);
struct DollyWarning {
    struct Node node;
    char row[48]; /* GadTools display caption, recalculated for each view. */
    const char *title; /* Complete caption, owned by this warning. */
    char *text;
    const char *button;
    DollyWarningAction action;
    /* Same return contract as action; ASL can be parented to the review. */
    int (*window_action)(DollyWarning *,struct Window *);
    void *context;
    unsigned index,delay_seconds;
    const DollyEndpoint *settings;
    int confirmed,can_keep,kept;
};
#define DOLLY_WARNING_MAX 40u
/* Optional two-state cycle beside the whole-list alternate action.
 * The selected state is returned only when that action is confirmed. */
typedef struct DollyWarningCycle {
    const char *label;
    const char **labels; /* Two labels and a NULL terminator. */
    unsigned eligible,initial;
    unsigned *selected;
} DollyWarningCycle;
struct DollyWarnings;
/* Called for a whole-list action after the cycle (if present) is read.
 * Return 1/2 to finish, -1 to cancel, or 0 to refresh the same window.
 * A continuation may append rows and replace the whole-list buttons.
 * It must keep action_all set and must not remove any displayed row. */
typedef int (*DollyWarningContinuation)(struct DollyWarnings *,int,void *);
typedef struct DollyWarnings {
    DollyWarning *items[DOLLY_WARNING_MAX];
    unsigned count;
    const char *window_title;
    const DollyWarning *mount_summary;
    int *mount_destination; /* Optional. Updated only on approval. */
    DollyWarning **choices; /* Optional caller-owned array for a single-choice review. */
    unsigned choice_capacity;
    int select_one; /* Use the built-in array as a single-choice list. */
    int resolve_rows; /* Resolve any unconfirmed row in place, including in an external list. */
    int information_only; /* Browsable rows with a single Close button. */
    const char *action_all; /* Browsable rows with one action for the whole list. */
    const DollyWarning *action_all_summary; /* Optional initial row for the whole-list action. */
    unsigned action_all_delay; /* Delay before any whole-list approval. */
    const char *alternate_all; /* Optional second whole-list action, returns 2. */
    const DollyWarning *restore_summary;
    const DollyWarningCycle *alternate_cycle;
    DollyWarningContinuation continue_all;
    void *continue_context;
    /* Optional picker on a stopped-operation summary; not called on Close. */
    void (*select_restore_file)(struct Window *,void *);
    void *restore_context;
    /* Optional status row populated by the picker callback. */
    DollyWarning *restore_feedback;
    /* Retain the window after successful approval. The next review consumes
     * it; clear closes it if preflight stops. The optional text is borrowed. */
    const char *keep_text;
    int keep_window;
    struct Window *retained_window;
    long retained_split; /* Divider position in thousandths of available width. */
    /* Optional presentation-only formatter for the selected row. Its
     * scratch output must live until the current rebuild returns. */
    const char *(*row_details)(const DollyWarning *,void *);
    void *row_details_context;
} DollyWarnings;
DollyWarning *dolly_warning_add(DollyWarnings *warnings,const char *title,
                               const char *details,const char *button);
/* Reserve mutable details with the row, before any user action. The
 * row owns its text buffer; callers may edit it but not reallocate it. */
DollyWarning *dolly_warning_add_reserved(DollyWarnings *warnings,const char *title,
                                        const char *details,const char *button,size_t room);
/* A single-choice review returns a one-based selection, or zero on cancellation.
 * A whole-list action returns 1 (proceed), 2 (alternate), 0 (cancel), or -1 (nothing displayed). */
int dolly_warnings_review(struct Window *parent,DollyWarnings *warnings);
/* Keep the window and selected row, discarding unselected branches.
 * Returns a one-based index relative to first, or 0 on cancel. */
int dolly_warnings_choose_and_keep(struct Window *parent,DollyWarnings *review,unsigned first);
/* Move confirmed rows and the window into an inline pending review.
 * Caller still owns any external choices array in review. */
int dolly_warnings_prepend_kept(DollyWarnings *pending,DollyWarnings *review);
void dolly_warnings_clear(DollyWarnings *warnings);
/* Present one informational result and optional detail/extra rows. */
void dolly_warnings_note(struct Window *parent,const char *title,const char *row,const char *result,
                         const char *detail,const char *extra_row,const char *extra);
/* Report a blocked operation after preflight without granting any action. */
void dolly_warnings_blocked(struct Window *parent,const char *title,const char *reason);
#endif
