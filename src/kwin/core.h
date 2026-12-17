#ifndef FASTTAB_CORE_H
#define FASTTAB_CORE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct FastTabItem {
    uint32_t source_width, source_height, display_width, display_height, x, y;
};

struct FastTabGrid {
    uint32_t columns, rows, item_height, total_width, total_height, title_height;
};

/* The caller owns a writable array of count items and the output grid.
 * Items may be null when count is zero. Source dimensions are preserved.
 * x and y are slot origins relative to the grid. title_height includes
 * the measured line height in logical pixels plus the gap below the preview.
 */
void fasttab_layout(struct FastTabItem *items, size_t count, uint32_t line_height, struct FastTabGrid *grid);

/* Directions: 0 left, 1 right, 2 up, 3 down. Unknown directions leave the
 * selection in place. Stale selections are clamped; empty lists return 0.
 */
size_t fasttab_move(size_t current, size_t columns, size_t count, int direction);

#ifdef __cplusplus
}
#endif

#endif
