const std = @import("std");
const layout = @import("layout.zig");
const navigation = @import("navigation.zig");

pub const FastTabItem = extern struct {
    source_width: u32,
    source_height: u32,
    display_width: u32,
    display_height: u32,
    x: u32,
    y: u32,
};

pub const FastTabGrid = layout.GridLayout;

export fn fasttab_layout(items: ?[*]FastTabItem, count: usize, line_height: u32, grid: *FastTabGrid) void {
    const windows: []FastTabItem = if (items) |ptr| ptr[0..count] else &.{};
    grid.* = layout.calculateBestLayout(windows, line_height +| layout.TITLE_SPACING);

    var positions = layout.itemPositions(windows, grid.*);
    while (positions.next()) |position| {
        windows[position.index].x = position.x;
        windows[position.index].y = position.y;
    }
}

export fn fasttab_move(current: usize, columns: usize, count: usize, direction: c_int) usize {
    if (count == 0) return 0;
    const selected = @min(current, count - 1);
    return switch (direction) {
        0 => navigation.moveSelectionLeft(selected, count),
        1 => navigation.moveSelectionRight(selected, count),
        2 => navigation.moveSelectionUp(selected, columns),
        3 => navigation.moveSelectionDown(selected, @min(columns, count - 1 - selected), count),
        else => selected,
    };
}

fn testItem(width: u32, height: u32) FastTabItem {
    return .{
        .source_width = width,
        .source_height = height,
        .display_width = undefined,
        .display_height = undefined,
        .x = undefined,
        .y = undefined,
    };
}

test "empty layout accepts a null item buffer" {
    var grid: FastTabGrid = undefined;
    fasttab_layout(null, 0, 16, &grid);
    try std.testing.expectEqualDeep(FastTabGrid{
        .columns = 0,
        .rows = 0,
        .item_height = 180,
        .total_width = 32,
        .total_height = 32,
    }, grid);
}

test "layout uses actual thumbnail widths and centers a partial row" {
    var items = ([_]FastTabItem{testItem(1600, 100)} ** 5) ++
        [_]FastTabItem{ testItem(100, 200), testItem(100, 100) };
    var grid: FastTabGrid = undefined;
    fasttab_layout(&items, items.len, 16, &grid);

    try std.testing.expectEqualDeep(FastTabGrid{
        .columns = 5,
        .rows = 2,
        .item_height = 180,
        .total_width = 1680,
        .total_height = 452,
    }, grid);
    try std.testing.expectEqualDeep(FastTabItem{
        .source_width = 1600,
        .source_height = 100,
        .display_width = 320,
        .display_height = 20,
        .x = 16,
        .y = 16,
    }, items[0]);
    try std.testing.expectEqual(@as(u32, 90), items[5].display_width);
    try std.testing.expectEqual(@as(u32, 699), items[5].x);
    try std.testing.expectEqual(@as(u32, 232), items[5].y);
    try std.testing.expectEqual(@as(u32, 801), items[6].x);
    try std.testing.expectEqual(@as(u32, 232), items[6].y);
}

test "tall grids retain their columns and include every item" {
    var items = [_]FastTabItem{testItem(1600, 100)} ** 200;
    var grid: FastTabGrid = undefined;
    fasttab_layout(&items, items.len, 32, &grid);

    try std.testing.expectEqual(@as(u32, 60), grid.item_height);
    try std.testing.expectEqual(@as(u32, 5), grid.columns);
    try std.testing.expectEqual(@as(u32, 40), grid.rows);
    const last = items[items.len - 1];
    try std.testing.expectEqual(grid.total_width - layout.PADDING, last.x + last.display_width);
    try std.testing.expectEqual(@as(u32, 32 + layout.TITLE_SPACING), grid.title_height);
    try std.testing.expectEqual(grid.total_height - layout.PADDING, last.y + grid.item_height + grid.title_height);
}

test "navigation wraps horizontally and clamps at incomplete rows" {
    try std.testing.expectEqual(@as(usize, 4), fasttab_move(0, 3, 5, 0));
    try std.testing.expectEqual(@as(usize, 0), fasttab_move(4, 3, 5, 1));
    try std.testing.expectEqual(@as(usize, 2), fasttab_move(2, 3, 5, 2));
    try std.testing.expectEqual(@as(usize, 4), fasttab_move(2, 3, 5, 3));
    try std.testing.expectEqual(@as(usize, 1), fasttab_move(4, 3, 5, 2));
}

test "navigation handles an empty list, stale indices, and invalid directions" {
    try std.testing.expectEqual(@as(usize, 0), fasttab_move(5, 0, 0, 0));
    try std.testing.expectEqual(@as(usize, 3), fasttab_move(5, 3, 4, 3));
    try std.testing.expectEqual(@as(usize, 1), fasttab_move(1, 0, 4, 3));
    try std.testing.expectEqual(@as(usize, 1), fasttab_move(1, 3, 4, -1));
    try std.testing.expectEqual(@as(usize, 3), fasttab_move(1, std.math.maxInt(usize), 4, 3));
}
