const std = @import("std");

// Visual design constants
pub const THUMBNAIL_HEIGHT: u32 = 180;
pub const MIN_THUMBNAIL_HEIGHT: u32 = 60;
pub const MAX_THUMBNAIL_WIDTH: u32 = 320;
pub const SPACING: u32 = 12;
pub const PADDING: u32 = 16;
pub const MAX_GRID_WIDTH: u32 = 1720;
pub const MAX_GRID_HEIGHT: u32 = 980;
pub const TITLE_FONT_SIZE: i32 = 16;
pub const TITLE_SPACING: u32 = 8;
pub const TITLE_HEIGHT: u32 = TITLE_SPACING + @as(u32, @intCast(TITLE_FONT_SIZE));

pub const ThumbnailSize = struct {
    width: u32,
    height: u32,
};

pub const GridLayout = extern struct {
    columns: u32,
    rows: u32,
    item_height: u32,
    total_width: u32,
    total_height: u32,
    title_height: u32 = TITLE_HEIGHT,
};

/// Calculate display dimensions for a thumbnail, preserving aspect ratio
/// and constraining to fit within max_width x max_height.
/// Tall/narrow windows are constrained by max_height, wide/short windows by max_width.
pub fn calculateThumbnailSize(thumb_width: u32, thumb_height: u32, max_width: u32, max_height: u32) ThumbnailSize {
    if (thumb_width == 0 or thumb_height == 0) {
        return .{ .width = max_width, .height = max_height };
    }

    const aspect_ratio = @as(f32, @floatFromInt(thumb_width)) / @as(f32, @floatFromInt(thumb_height));

    // Start by fitting to max_height
    var width = @as(f32, @floatFromInt(max_height)) * aspect_ratio;
    var height = @as(f32, @floatFromInt(max_height));

    // If width exceeds max_width, constrain by max_width instead
    if (width > @as(f32, @floatFromInt(max_width))) {
        width = @as(f32, @floatFromInt(max_width));
        height = width / aspect_ratio;
    }

    const final_width = if (width < 1.0) 1 else @as(u32, @intFromFloat(width));
    const final_height = if (height < 1.0) 1 else @as(u32, @intFromFloat(height));

    return .{ .width = final_width, .height = final_height };
}

/// Items provide source_width, source_height, display_width, and display_height.
pub fn calculateGridLayout(items: anytype, target_height: u32) GridLayout {
    return gridWithTitle(items, target_height, TITLE_HEIGHT);
}

fn gridWithTitle(items: anytype, target_height: u32, title_height: u32) GridLayout {
    if (items.len == 0) {
        return .{
            .columns = 0,
            .rows = 0,
            .item_height = target_height,
            .title_height = title_height,
            .total_width = PADDING * 2,
            .total_height = PADDING * 2,
        };
    }

    var total_item_width: u64 = 0;
    for (items) |*item| {
        const size = calculateThumbnailSize(item.source_width, item.source_height, MAX_THUMBNAIL_WIDTH, target_height);
        item.display_width = size.width;
        item.display_height = size.height;
        total_item_width += size.width;
    }

    const available_width = MAX_GRID_WIDTH - PADDING * 2;
    const average_width: u32 = @intCast(total_item_width / items.len);
    var columns: u32 = @intCast(@min(items.len, (available_width + SPACING) / (average_width + SPACING)));
    const row_stride = target_height +| title_height +| SPACING;

    // Keep as many columns as fit, even if the height requires shrinking the
    // thumbnails or the backend scaling the entire grid. Check actual widths:
    // a row of wide items may exceed the estimate based on the overall average.
    search: while (true) {
        var max_row_width: u32 = 0;
        var start: usize = 0;
        while (start < items.len) {
            const count = @min(columns, items.len - start);
            const row_width = calculateRowWidth(items, start, count);
            if (row_width > available_width) {
                columns -= 1;
                continue :search;
            }
            max_row_width = @max(max_row_width, row_width);
            start += count;
        }

        const rows: u32 = @intCast(@min(1 + (items.len - 1) / columns, std.math.maxInt(u32)));
        return .{
            .columns = columns,
            .rows = rows,
            .item_height = target_height,
            .title_height = title_height,
            .total_width = PADDING * 2 + max_row_width,
            .total_height = PADDING * 2 +| target_height +| title_height +| ((rows - 1) *| row_stride),
        };
    }
}

pub fn calculateBestLayout(items: anytype, title_height: u32) GridLayout {
    var height = THUMBNAIL_HEIGHT;
    var grid = gridWithTitle(items, height, title_height);
    while (grid.total_height > MAX_GRID_HEIGHT and height > MIN_THUMBNAIL_HEIGHT) {
        height -= 10;
        grid = gridWithTitle(items, height, title_height);
    }
    return grid;
}

pub fn calculateRowWidth(items: anytype, start_idx: usize, count: usize) u32 {
    if (start_idx >= items.len or count == 0) return 0;
    const row = items[start_idx..][0..@min(count, items.len - start_idx)];
    var width = row[0].display_width;
    for (row[1..]) |*item| width +|= SPACING +| item.display_width;
    return width;
}

const ItemPosition = struct {
    index: usize,
    x: u32,
    y: u32,
};

/// Iterate over variable-width thumbnail slots in list order. Each row is
/// horizontally centered, and y is the slot top before preview centering.
pub fn itemPositions(items: anytype, grid: GridLayout) ItemPositions(@TypeOf(items)) {
    return .{ .items = items, .grid = grid };
}

fn ItemPositions(comptime Items: type) type {
    return struct {
        items: Items,
        grid: GridLayout,
        index: usize = 0,
        row_end: usize = 0,
        x: u32 = 0,
        y: u32 = 0,

        pub fn next(self: *@This()) ?ItemPosition {
            if (self.index == self.items.len or self.grid.columns == 0) return null;
            if (self.index == self.row_end) {
                const row = self.index / self.grid.columns;
                if (row >= self.grid.rows) return null;
                const count = @min(self.grid.columns, self.items.len - self.index);
                const width = calculateRowWidth(self.items, self.index, count);
                self.row_end = self.index + count;
                self.x = (self.grid.total_width -| width) / 2;
                const stride = self.grid.item_height +| self.grid.title_height +| SPACING;
                self.y = PADDING +| (@as(u32, @intCast(row)) *| stride);
            }

            const position = ItemPosition{ .index = self.index, .x = self.x, .y = self.y };
            self.x +|= self.items[self.index].display_width +| SPACING;
            self.index += 1;
            return position;
        }
    };
}
