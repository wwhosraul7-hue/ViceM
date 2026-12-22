// Adapted from letilav0/VISE, Copyright (c) 2026 letilav0. MIT, see LICENSE.
#include "map_rows.hpp"

#include <algorithm>
#include <cstring>

namespace vise::core {
namespace {

uint64_t array_slot(uint64_t array, uint32_t index) noexcept
{
    return array + kMapVmArrayElements + 8u * static_cast<uint64_t>(index);
}

struct BoundList {
    uint64_t list = 0u;
    uint64_t storage = 0u;
    uint32_t count = 0u;
    uint32_t changes = 0u;
};

bool read_bound_list(
    const MapRowHeap& heap,
    uint64_t field,
    uint32_t list_kind,
    BoundList& out,
    std::string* out_error = nullptr)
{
    auto fail = [&](const char* msg) {
        if (out_error)
            *out_error = msg;
        return false;
    };
    if (!field)
        return fail("list field is null");
    uint64_t list = 0u;
    if (!heap.read_u64(field, list) || !list)
        return fail("list field holds no list");
    uint32_t kind = 0u;
    uint64_t klass = 0u;
    uint64_t bytes = 0u;
    if (!heap.object_info(list, kind, klass, bytes) || kind != list_kind)
        return fail("list object has unexpected type");
    uint64_t storage = 0u;
    uint32_t count = 0u;
    uint32_t changes = 0u;
    if (!heap.read_u64(list + kMapVmListStorage, storage) || !storage ||
        !heap.read_u32(list + kMapVmListCount, count) ||
        !heap.read_u32(list + kMapVmListChanges, changes))
        return fail("list fields are not readable");
    out = {list, storage, count, changes};
    return true;
}

bool read_wrapped_element(
    const MapRowHeap& heap,
    uint64_t storage,
    uint32_t index,
    uint32_t expected_item_kind,
    uint64_t& out_wrapper,
    uint64_t& out_item) noexcept
{
    uint64_t wrapper = 0u;
    if (!heap.read_u64(array_slot(storage, index), wrapper) || !wrapper)
        return false;
    uint64_t item = 0u;
    if (!heap.read_u64(wrapper + kMapVmFields, item) || !item)
        return false;
    uint32_t kind = 0u;
    uint64_t klass = 0u;
    uint64_t bytes = 0u;
    if (!heap.object_info(item, kind, klass, bytes) || kind != expected_item_kind)
        return false;
    out_wrapper = wrapper;
    out_item = item;
    return true;
}

uint32_t row_kind_hash(MapStripRowKind kind) noexcept
{
    switch (kind) {
    case MapStripRowKind::Marker:
        return kMapEntryType;
    case MapStripRowKind::Group:
        return kMapGroupType;
    case MapStripRowKind::Heading:
        return kMapSubHeadingType;
    case MapStripRowKind::Section:
        return kMapSectionType;
    }
    return 0u;
}

uint32_t row_template_hash(MapStripRowKind kind) noexcept
{
    switch (kind) {
    case MapStripRowKind::Marker:
        return kMapEntryTemplate;
    case MapStripRowKind::Group:
        return kMapGroupTemplate;
    case MapStripRowKind::Heading:
        return kMapSubHeadingTemplate;
    case MapStripRowKind::Section:
        return kMapSectionTemplate;
    }
    return 0u;
}

uint64_t row_min_bytes(MapStripRowKind kind) noexcept
{
    switch (kind) {
    case MapStripRowKind::Marker:
        return kMapEntryBytes;
    case MapStripRowKind::Group:
        return kMapGroupBytes;
    case MapStripRowKind::Heading:
        return kMapSubHeadingBytes;
    case MapStripRowKind::Section:
        return kMapSectionBytes;
    }
    return 0u;
}

uint64_t row_class_of(const MapStripClasses& classes, MapStripRowKind kind) noexcept
{
    switch (kind) {
    case MapStripRowKind::Marker:
        return classes.entry;
    case MapStripRowKind::Group:
        return classes.group;
    case MapStripRowKind::Heading:
        return classes.heading;
    case MapStripRowKind::Section:
        return classes.section;
    }
    return 0u;
}

bool row_matches(const MapRowHeap& heap, const MapStripRow& row, uint64_t entry) noexcept
{
    if (!entry)
        return false;
    uint32_t kind = 0u;
    uint64_t klass = 0u;
    uint64_t bytes = 0u;
    if (!heap.object_info(entry, kind, klass, bytes) || kind != row_kind_hash(row.kind))
        return false;
    uint32_t key = 0u;
    if (!heap.read_u32(entry + kMapEntryKey, key) || key != 0u)
        return false;
    const uint64_t field =
        row.kind == MapStripRowKind::Marker ? kMapEntryBlip : kMapEntryText;
    uint32_t value = 0u;
    return heap.read_u32(entry + field, value) && value == row.value;
}

bool any_ours_entry(const MapRowHeap& heap, uint64_t entry) noexcept
{
    if (!entry)
        return false;
    uint32_t kind = 0u;
    uint64_t klass = 0u;
    uint64_t bytes = 0u;
    if (!heap.object_info(entry, kind, klass, bytes))
        return false;
    if (kind != kMapEntryType && kind != kMapGroupType && kind != kMapSubHeadingType && kind != kMapSectionType)
        return false;
    uint32_t key = 0u;
    return heap.read_u32(entry + kMapEntryKey, key) && key == 0u;
}

bool write_strip_row(MapRowHeap& heap, const MapStripRow& row, uint64_t entry) noexcept
{
    if (!heap.write_u32(entry + kMapEntryWord, row_template_hash(row.kind)))
        return false;
    if (row.kind == MapStripRowKind::Marker) {
        return heap.write_u32(entry + kMapEntryBlip, row.value) &&
               heap.write_u32(entry + kMapEntryBlipAgain, row.value);
    }
    if (row.kind == MapStripRowKind::Group && !heap.write_u32(entry + kMapEntryBlip, row.symbol))
        return false;
    return heap.write_u32(entry + kMapEntryText, row.value);
}

bool notify_strip_row(MapRowHeap& heap, const MapStripRow& row, uint64_t entry) noexcept
{
    switch (row.kind) {
    case MapStripRowKind::Marker:
        return heap.notify_field(entry + kMapEntryWord) &&
               heap.notify_field(entry + kMapEntryBlip) &&
               heap.notify_field(entry + kMapEntryBlipAgain);
    case MapStripRowKind::Group:
        return heap.notify_field(entry + kMapEntryWord) &&
               heap.notify_field(entry + kMapEntryText) &&
               heap.notify_field(entry + kMapEntryBlip);
    case MapStripRowKind::Section:
    case MapStripRowKind::Heading:
        return heap.notify_field(entry + kMapEntryWord) &&
               heap.notify_field(entry + kMapEntryText);
    }
    return false;
}

struct StripAt {
    uint64_t list = 0u;
    uint64_t storage = 0u;
    uint32_t count = 0u;
    uint32_t changes = 0u;
    uint64_t items = 0u;
};

bool read_strip(const MapRowHeap& heap, uint64_t source, StripAt& out, std::string* out_error = nullptr)
{
    auto fail = [&](const char* msg) {
        if (out_error)
            *out_error = msg;
        return false;
    };
    if (!source)
        return fail("map source is null");
    uint64_t strip_obj = 0u;
    uint32_t kind = 0u;
    uint64_t klass = 0u;
    uint64_t bytes = 0u;
    if (!heap.read_u64(source + kMapSourceStrip, strip_obj) || !strip_obj ||
        !heap.object_info(strip_obj, kind, klass, bytes) || kind != kMapStripType)
        return fail("the map's source holds no strip");
    uint64_t items = 0u;
    if (!heap.read_u64(strip_obj + kMapStripItems, items) || !items ||
        !heap.object_info(items, kind, klass, bytes) || kind != kMapStripItemsType)
        return fail("the strip holds no items");
    BoundList bound{};
    if (!read_bound_list(heap, strip_obj + kMapStripSource, kMapStripBoundType, bound, out_error))
        return false;
    uint64_t ref_tag = 0u;
    if (!heap.object_info(bound.storage, kind, klass, bytes) || kind != kMapVmArrayType ||
        !heap.read_u64(bound.storage + kMapVmArrayRefTagOffset, ref_tag) ||
        ref_tag != kMapVmArrayRefTag)
        return fail("the strip's entries are not in an array of references");
    out = {bound.list, bound.storage, bound.count, bound.changes, items};
    return true;
}

bool read_descriptor_template(const MapRowHeap& heap, uint64_t rows_ptr, uint32_t relative,
                              uint32_t& out_template) noexcept
{
    const uint64_t row = rows_ptr + kMapItemRowBytes * static_cast<uint64_t>(relative);
    uint64_t path = 0u;
    if (!heap.read_u64(row + kMapItemRowPath, path) || path == 0u)
        return false;
    return heap.read_u32(row + kMapItemRowTemplate, out_template);
}

bool rows_bound(const MapRowHeap& heap, uint64_t items, const MapStripRow* rows,
                std::size_t row_count)
{
    if (row_count == 0u)
        return true;
    uint32_t realized = 0u;
    uint64_t descriptors = 0u;
    if (!heap.read_u32(items + kMapItemsRowCount, realized) ||
        !heap.read_u64(items + kMapItemsRows, descriptors) || descriptors == 0u)
        return false;
    if (realized == 0u || realized > row_count)
        return false;
    std::vector<uint32_t> templates(realized);
    for (uint32_t rel = 0u; rel < realized; ++rel) {
        if (!read_descriptor_template(heap, descriptors, rel, templates[rel]))
            return false;
    }
    for (std::size_t start = 0u; start < row_count; ++start) {
        bool all_match = true;
        for (uint32_t rel = 0u; rel < realized; ++rel) {
            const std::size_t idx = (start + rel) % row_count;
            if (templates[rel] != row_template_hash(rows[idx].kind)) {
                all_match = false;
                break;
            }
        }
        if (all_match)
            return true;
    }
    return false;
}

uint64_t title_past(const MapRowHeap& heap, const StripAt& at, uint32_t count) noexcept
{
    uint32_t array_len = 0u;
    if (!heap.read_u32(at.storage + kMapVmArrayLength, array_len) ||
        array_len != 2u * count + 1u)
        return 0u;
    uint64_t title = 0u;
    uint32_t kind = 0u;
    uint64_t klass = 0u;
    uint64_t bytes = 0u;
    if (!heap.read_u64(array_slot(at.storage, count), title) || !title ||
        !heap.object_info(title, kind, klass, bytes) || kind != kMapVmArrayType)
        return 0u;
    return title;
}

uint64_t title_array_matching(const MapRowHeap& heap, const StripAt& at,
                              const MapStripShown& shown) noexcept
{
    if (at.count != shown.rows.size())
        return 0u;
    const uint64_t title = title_past(heap, at, at.count);
    if (!title)
        return 0u;
    for (uint32_t i = 0u; i < at.count; ++i) {
        uint64_t entry = 0u;
        if (!heap.read_u64(array_slot(at.storage, i), entry) ||
            !row_matches(heap, shown.rows[i], entry))
            return 0u;
    }
    return title;
}

bool put_back_strip(MapRowHeap& heap, uint64_t source, const StripAt& at, uint64_t title,
                    const MapStripHeld& saved, bool& installed) noexcept
{
    if (!installed && !heap.write_ref(at.list + kMapVmListStorage, title))
        return false;
    installed = true;
    if (!heap.write_u32(at.list + kMapVmListCount, saved.count) ||
        !heap.write_u32(at.list + kMapVmListChanges, at.changes + 1u))
        return false;
    const bool heading_ok =
        heap.write_u32(source + kMapSourceHeading, saved.heading) &&
        heap.notify_field(source + kMapSourceHeading);
    const bool rebuild_ok = heap.rebuild_items(at.items, saved.count, saved.focus);
    return heading_ok && rebuild_ok;
}

bool verify_strip_kept(const MapRowHeap& heap, uint64_t source, const MapStripRow* rows,
                       std::size_t row_count, StripAt& out_at, std::string& out_error,
                       const char* when)
{
    if (!read_strip(heap, source, out_at, &out_error))
        return false;
    const auto count = static_cast<uint32_t>(row_count);
    if (title_past(heap, out_at, count) == 0u) {
        out_error = std::string(when) + ", the strip no longer holds our array";
        return false;
    }
    if (out_at.count != count) {
        out_error = std::string(when) + ", the strip count changed";
        return false;
    }
    for (uint32_t i = 0u; i < count; ++i) {
        uint64_t entry = 0u;
        if (!heap.read_u64(array_slot(out_at.storage, i), entry) ||
            !row_matches(heap, rows[i], entry)) {
            out_error = std::string(when) + ", entry " + std::to_string(i) + " is no longer ours";
            return false;
        }
    }
    return true;
}

bool restore_after_error(MapRowHeap& heap, uint64_t source, uint32_t count,
                         const MapStripHeld& held, MapStripShown& next)
{
    StripAt at{};
    if (!read_strip(heap, source, at))
        return false;
    const uint64_t title = title_past(heap, at, count);
    if (title != 0u)
        return put_back_strip(heap, source, at, title, held, next.title_installed);
    uint32_t cur_heading = 0u;
    if (!heap.read_u32(source + kMapSourceHeading, cur_heading))
        return false;
    if (cur_heading != next.heading)
        return true;
    next.heading_pending = heap.write_u32(source + kMapSourceHeading, held.heading);
    return next.heading_pending && heap.notify_field(source + kMapSourceHeading);
}

} // namespace

MapFilterAddResult map_filter_rows_add(
    MapRowHeap& heap,
    MapRowHeap& rollback,
    const std::function<uint64_t()>& rows_field,
    const std::vector<MapFilterRowSpec>& ours,
    bool stageOnly)
{
    MapFilterAddResult result{};
    auto fail = [&](std::string msg) {
        result.error = std::move(msg);
        return result;
    };
    if (ours.empty()) {
        result.ok = true;
        return result;
    }
    BoundList list{};
    if (!read_bound_list(heap, rows_field(), kMapRowListType, list, &result.error))
        return result;
    const uint32_t titles = list.count;
    if (titles == 0u)
        return fail("the list holds no title row to copy");
    if (ours.size() > UINT32_MAX - titles)
        return fail("too many rows");
    const auto count = static_cast<uint32_t>(ours.size());
    const uint32_t end = titles + count;

    uint32_t storage_kind = 0u;
    uint64_t storage_class = 0u;
    uint64_t storage_bytes = 0u;
    uint32_t room = 0u;
    uint64_t ref_tag = 0u;
    if (!heap.object_info(list.storage, storage_kind, storage_class, storage_bytes) ||
        storage_kind != kMapVmArrayType ||
        !heap.read_u64(list.storage + kMapVmArrayRefTagOffset, ref_tag) ||
        ref_tag != kMapVmArrayRefTag)
        return fail("the list's storage is not an array of references");
    if (!heap.read_u32(list.storage + kMapVmArrayLength, room))
        return fail("the list's room is not readable");
    if (end > room) {
        return fail("the list holds " + std::to_string(titles) + " rows in room for " +
                    std::to_string(room) + ", needs " + std::to_string(end));
    }

    uint64_t last_wrapper = 0u;
    uint64_t last_row = 0u;
    for (uint32_t i = 0u; i < titles; ++i) {
        uint64_t wrapper = 0u;
        uint64_t row = 0u;
        if (!read_wrapped_element(heap, list.storage, i, kMapRowItemType, wrapper, row))
            return fail("element " + std::to_string(i) + " holds no title row");
        uint32_t wrapper_kind = 0u;
        uint64_t wrapper_class = 0u;
        uint64_t wrapper_bytes = 0u;
        uint32_t row_id = 0u;
        if (!heap.object_info(wrapper, wrapper_kind, wrapper_class, wrapper_bytes) ||
            wrapper_kind != kMapRowWrapperType ||
            !heap.read_u32(row + kMapFilterRowId, row_id) || row_id != i)
            return fail("element " + std::to_string(i) + " is not a valid wrapper for row " +
                        std::to_string(i));
        last_wrapper = wrapper;
        last_row = row;
    }

    uint32_t wrapper_kind = 0u;
    uint64_t wrapper_class = 0u;
    uint64_t wrapper_bytes = 0u;
    uint32_t row_kind = 0u;
    uint64_t row_class = 0u;
    uint64_t row_bytes = 0u;
    if (!heap.object_info(last_wrapper, wrapper_kind, wrapper_class, wrapper_bytes) ||
        !heap.object_info(last_row, row_kind, row_class, row_bytes) ||
        wrapper_bytes < kMapVmFields + 8u || row_bytes < kMapVmFields + kMapFilterRowBytes)
        return fail("the template wrapper or row class is too small");

    for (uint32_t i = titles; i < end; ++i) {
        uint64_t existing = 0u;
        if (!heap.read_u64(array_slot(list.storage, i), existing) || existing != 0u)
            return fail("the list's storage slot " + std::to_string(i) + " is not empty");
    }

    // Spare slots root the wrappers across allocations without exposing them
    // to the UI until all rows are built.
    uint32_t staged = titles;
    bool ok = true;
    for (uint32_t offset = 0u; offset < count; ++offset) {
        const uint32_t index = titles + offset;
        uint64_t wrapper = 0u;
        if (!heap.make_object(wrapper_class, wrapper) || !wrapper) {
            result.error = "the title made no row wrapper";
            ok = false;
            break;
        }
        BoundList fresh{};
        if (!read_bound_list(heap, rows_field(), kMapRowListType, fresh, &result.error) ||
            !heap.set_element(fresh.storage, index, wrapper)) {
            if (result.error.empty())
                result.error = "could not stage row wrapper";
            ok = false;
            break;
        }
        ++staged;

        uint64_t made = 0u;
        if (!heap.make_object(row_class, made) || !made) {
            result.error = "the title made no row";
            ok = false;
            break;
        }
        if (!read_bound_list(heap, rows_field(), kMapRowListType, fresh, &result.error)) {
            ok = false;
            break;
        }
        uint64_t staged_wrapper = 0u;
        uint64_t tmpl_wrapper = 0u;
        uint64_t tmpl_row = 0u;
        const auto& spec = ours[offset];
        // The highlighted stock row has (1, 1) here, the other tabs (0, 0).
        // Set the pair on our own row even when Story itself has no pending objective.
        const uint32_t mark = spec.marked ? 1u : 0u;
        if (!heap.read_u64(array_slot(fresh.storage, index), staged_wrapper) || !staged_wrapper ||
            !read_wrapped_element(heap, fresh.storage, titles - 1u, kMapRowItemType, tmpl_wrapper,
                                  tmpl_row)) {
            result.error = "the template or staged row moved out of the list";
            ok = false;
            break;
        }
        if (!heap.write_ref(staged_wrapper + kMapVmFields, made) ||
            !heap.copy_fields(tmpl_row, made, row_bytes) ||
            !heap.write_u32(made + kMapFilterRowId, index) ||
            !heap.write_u32(made + kMapFilterRowPicture, static_cast<uint32_t>(spec.picture)) ||
            !heap.write_u32(made + kMapFilterRowPicture + 4u,
                            static_cast<uint32_t>(spec.picture >> 32u)) ||
            !heap.write_u32(made + kMapFilterRowLabel, spec.label) ||
            !heap.write_u32(made + kMapFilterRowHighlightA, mark) ||
            !heap.write_u32(made + kMapFilterRowHighlightB, mark)) {
            result.error = "failed to populate staged row";
            ok = false;
            break;
        }
    }

    auto rollback_staged = [&](uint32_t keep_count) {
        BoundList live{};
        if (!read_bound_list(rollback, rows_field(), kMapRowListType, live) ||
            live.count < titles + keep_count || live.count > staged)
            return;
        if (live.count != titles + keep_count) {
            if (!rollback.write_u32(live.list + kMapVmListCount, titles + keep_count))
                return;
            (void)rollback.write_u32(live.list + kMapVmListChanges, live.changes + 1u);
        }
        for (uint32_t i = titles + keep_count; i < staged; ++i)
            (void)rollback.set_element(live.storage, i, 0u);
    };

    if (!ok) {
        if (staged > titles)
            rollback_staged(0u);
        return result;
    }

    // VI:MP can also hide title rows. Its caller will shift the staged rows
    // along with them, then append at each final visible index.
    if (stageOnly) {
        result.ok = true;
        result.titles = titles;
        return result;
    }
    uint32_t published = 0u;
    for (uint32_t added = 1u; added <= count; ++added) {
        const uint64_t field = rows_field();
        BoundList cur_list{};
        if (!read_bound_list(heap, field, kMapRowListType, cur_list, &result.error)) {
            rollback_staged(published);
            if (published > 0u) {
                result.titles = titles;
                result.added = published;
            }
            return result;
        }
        if (!heap.write_u32(cur_list.list + kMapVmListCount, titles + added) ||
            !heap.write_u32(cur_list.list + kMapVmListChanges, cur_list.changes + 1u) ||
            !heap.notify_appended(field)) {
            result.error = "failed to notify filter row append";
            rollback_staged(published);
            if (published > 0u) {
                result.titles = titles;
                result.added = published;
            }
            return result;
        }
        published = added;
    }
    result.ok = true;
    result.titles = titles;
    result.added = count;
    return result;
}

bool map_filter_row_key(
    const MapRowHeap& heap,
    uint64_t source,
    uint32_t index,
    uint32_t& out_key,
    std::string* out_error)
{
    BoundList list{};
    if (!read_bound_list(heap, source + kMapSourceRows, kMapRowListType, list, out_error))
        return false;
    uint64_t wrapper = 0u;
    uint64_t row = 0u;
    if (index >= list.count ||
        !read_wrapped_element(heap, list.storage, index, kMapRowItemType, wrapper, row)) {
        if (out_error)
            *out_error = "the list has no row " + std::to_string(index);
        return false;
    }
    if (!heap.read_u32(row + kMapFilterRowLabel, out_key)) {
        if (out_error)
            *out_error = "row label is not readable";
        return false;
    }
    return true;
}

MapStripShowResult map_marker_strip_show(
    MapRowHeap& heap,
    MapRowHeap& rollback,
    const std::function<uint64_t()>& source_fn,
    std::optional<MapStripShown>& shown,
    const MapStripRequest& request)
{
    MapStripShowResult result{};
    auto fail = [&](std::string msg) {
        result.error = std::move(msg);
        return result;
    };

    const uint64_t initial_source = source_fn();
    StripAt at{};
    if (!read_strip(heap, initial_source, at, &result.error))
        return result;
    const uint64_t existing_title =
        shown.has_value() ? title_array_matching(heap, at, *shown) : 0u;
    uint32_t current_heading = 0u;
    if (!heap.read_u32(initial_source + kMapSourceHeading, current_heading))
        return fail("the heading is not readable");

    MapStripHeld previous{at.count, 0u, current_heading};
    if (!heap.read_u32(at.items + kMapItemsFocus, previous.focus))
        return fail("the strip's focus is not readable");
    MapStripHeld held = previous;
    if (existing_title != 0u) {
        const bool same_rows =
            shown->category == request.category && shown->heading == request.heading &&
            shown->rows.size() == request.row_count &&
            std::equal(shown->rows.begin(), shown->rows.end(), request.rows);
        if (!request.focus_moved && same_rows &&
            current_heading == request.heading &&
            rows_bound(heap, at.items, request.rows, request.row_count)) {
            result.ok = true;
            result.changed = false;
            return result;
        }
        held = shown->title;
    } else if (shown && shown->heading == current_heading) {
        held.heading = shown->title.heading;
        previous.heading = held.heading;
    }

    std::vector<uint64_t> row_classes(request.row_count);
    for (std::size_t i = 0u; i < request.row_count; ++i) {
        const uint64_t klass = row_class_of(request.classes, request.rows[i].kind);
        if (klass == 0u)
            return fail("the script registered no class for a requested strip row kind");
        row_classes[i] = klass;
    }

    uint64_t array_class = 0u;
    if (!heap.read_u64(at.storage + kMapVmArrayClass, array_class) || array_class == 0u)
        return fail("the entries' array class is not readable");
    if (request.row_count > (UINT32_MAX - 1u) / 2u)
        return fail("too many rows");
    const auto count = static_cast<uint32_t>(request.row_count);

    MapStripShown next{};
    next.category = request.category;
    if (count != 0u)
        next.rows.assign(request.rows, request.rows + count);
    next.heading = request.heading;
    next.title = held;

    uint64_t made = 0u;
    if (!heap.make_array(array_class, 2u * count + 1u, made) || !made)
        return fail("the title made no array for our entries");

    const uint64_t source_after_array = source_fn();
    if (!read_strip(heap, source_after_array, at, &result.error))
        return result;
    if (existing_title != 0u && !title_array_matching(heap, at, *shown))
        return fail("the strip changed while allocating its entries");

    // Keep the previous array rooted until we can replace it with the stock array.
    if (!heap.set_element(made, count, at.storage))
        return fail("failed to retain previous strip array");
    const uint64_t storage_field = at.list + kMapVmListStorage;
    if (!heap.write_ref(storage_field, made)) {
        // The VM writes the reference before marking the collector's card.
        uint64_t installed = 0u;
        if (rollback.read_u64(storage_field, installed) && installed == made)
            (void)rollback.write_ref(storage_field, at.storage);
        return fail("failed to install strip array");
    }
    const bool cleared = heap.write_u32(at.list + kMapVmListCount, 0u);
    if (!cleared || !heap.write_u32(at.list + kMapVmListChanges, at.changes + 1u)) {
        if (rollback.write_ref(at.list + kMapVmListStorage, at.storage) && cleared)
            (void)rollback.write_u32(at.list + kMapVmListCount, at.count);
        return fail("failed to reset strip count");
    }

    auto fill_rows = [&]() -> bool {
        for (uint32_t i = 0u; i < count; ++i) {
            const MapStripRow& row = request.rows[i];
            uint64_t entry = 0u;
            if (!heap.make_object(row_classes[i], entry) || !entry) {
                result.error = "the title made no strip row object";
                return false;
            }
            uint32_t obj_kind = 0u;
            uint64_t obj_class = 0u;
            uint64_t obj_bytes = 0u;
            if (!heap.object_info(entry, obj_kind, obj_class, obj_bytes) ||
                obj_kind != row_kind_hash(row.kind) ||
                obj_bytes < kMapVmFields + row_min_bytes(row.kind)) {
                result.error = "registered strip class made an unexpected object";
                return false;
            }
            for (uint64_t off = kMapVmFields; off < obj_bytes; off += 4u) {
                const uint64_t clamped = std::min(off, obj_bytes - 4u);
                if (!heap.write_u32(entry + clamped, 0u)) {
                    result.error = "failed to clear strip row object";
                    return false;
                }
            }
            if (!write_strip_row(heap, row, entry)) {
                result.error = "failed to write strip row fields";
                return false;
            }
            StripAt cur{};
            if (!read_strip(heap, source_fn(), cur, &result.error) ||
                !heap.set_element(cur.storage, i, entry) ||
                !heap.set_element(cur.storage, count + 1u + i, entry)) {
                if (result.error.empty())
                    result.error = "failed to store strip row entry";
                return false;
            }
        }

        uint64_t src = source_fn();
        StripAt cur{};
        if (!read_strip(heap, src, cur, &result.error) ||
            !heap.write_u32(cur.list + kMapVmListCount, count) ||
            !heap.write_u32(cur.list + kMapVmListChanges, cur.changes + 1u)) {
            if (result.error.empty())
                result.error = "failed to publish strip row count";
            return false;
        }
        if (!verify_strip_kept(heap, src, request.rows, request.row_count, cur, result.error,
                               "once stored"))
            return false;

        if (!heap.write_u32(src + kMapSourceHeading, request.heading) ||
            !heap.notify_field(src + kMapSourceHeading)) {
            result.error = "failed to notify strip heading";
            return false;
        }
        src = source_fn();
        if (!verify_strip_kept(heap, src, request.rows, request.row_count, cur, result.error,
                               "once the heading was told of"))
            return false;

        for (uint32_t i = 0u; i < count; ++i) {
            src = source_fn();
            if (!read_strip(heap, src, cur, &result.error))
                return false;
            uint64_t entry = 0u;
            if (!heap.read_u64(array_slot(cur.storage, i), entry) || !entry ||
                !notify_strip_row(heap, request.rows[i], entry)) {
                result.error = "failed to notify strip row fields";
                return false;
            }
        }
        src = source_fn();
        if (!verify_strip_kept(heap, src, request.rows, request.row_count, cur, result.error,
                               "once their fields were told of"))
            return false;

        if (!heap.notify_field(src + kMapSourceFilled)) {
            result.error = "failed to notify strip fill";
            return false;
        }
        src = source_fn();
        if (!verify_strip_kept(heap, src, request.rows, request.row_count, cur, result.error,
                               "once the fill was told of"))
            return false;

        const uint32_t clamped_focus = count == 0u ? 0u : std::min(request.focus, count - 1u);
        if (!heap.rebuild_items(cur.items, count, clamped_focus)) {
            result.error = "failed to rebuild strip items";
            return false;
        }
        src = source_fn();
        if (!verify_strip_kept(heap, src, request.rows, request.row_count, cur, result.error,
                               "once the strip's items were rebuilt"))
            return false;
        if (!rows_bound(heap, cur.items, request.rows, request.row_count)) {
            result.error = "once the strip's items were rebuilt, the marker rows were not bound";
            return false;
        }
        if (existing_title != 0u) {
            StripAt parent{};
            parent.storage = title_past(heap, cur, count);
            parent.count = previous.count;
            const uint64_t title = title_array_matching(heap, parent, *shown);
            if (!title || !heap.set_element(cur.storage, count, title)) {
                result.error = "failed to retain the title strip";
                return false;
            }
        }
        return true;
    };

    auto recover = [&]() {
        const bool restored = restore_after_error(rollback, source_fn(), count, previous, next);
        if (!existing_title) {
            if (restored)
                shown.reset();
            else
                shown = std::move(next);
        }
    };
    bool filled = false;
    try {
        filled = fill_rows();
    } catch (...) {
        recover();
        throw;
    }
    if (!filled) {
        recover();
        return result;
    }

    shown = std::move(next);
    result.ok = true;
    result.changed = true;
    return result;
}

MapStripGiveBackResult map_marker_strip_give_back(
    MapRowHeap& heap,
    uint64_t source,
    std::optional<MapStripShown>& shown)
{
    MapStripGiveBackResult result{};
    if (!shown.has_value()) {
        result.ok = true;
        result.back = MapStripBack::Nothing;
        return result;
    }
    MapStripShown& saved = *shown;

    StripAt at{};
    if (!read_strip(heap, source, at, &result.error))
        return result;
    const uint64_t title = saved.title_installed ? at.storage : title_array_matching(heap, at, saved);
    if (title == 0u) {
        uint32_t cur_heading = 0u;
        if (!heap.read_u32(source + kMapSourceHeading, cur_heading)) {
            result.error = "the heading is not readable";
            return result;
        }
        if (cur_heading == saved.heading ||
            (saved.heading_pending && cur_heading == saved.title.heading)) {
            saved.heading_pending = cur_heading == saved.title.heading ||
                                    heap.write_u32(source + kMapSourceHeading, saved.title.heading);
            if (!saved.heading_pending || !heap.notify_field(source + kMapSourceHeading)) {
                result.error = "failed to restore strip heading";
                return result;
            }
            result.back = MapStripBack::FilledHeadingRestored;
        } else {
            result.back = MapStripBack::Filled;
        }
        shown.reset();
        result.ok = true;
        return result;
    }

    if (!put_back_strip(heap, source, at, title, saved.title, saved.title_installed)) {
        result.error = "failed to put back title strip";
        return result;
    }
    shown.reset();
    result.ok = true;
    result.back = MapStripBack::PutBack;
    return result;
}

MapStripLayResult map_marker_strip_lay(
    MapRowHeap& heap,
    uint64_t source,
    uint64_t delegate_obj,
    uint32_t start,
    uint32_t end)
{
    MapStripLayResult result{};
    StripAt at{};
    if (!read_strip(heap, source, at)) {
        result.ok = true;
        return result;
    }
    const uint32_t count = at.count;
    if (title_past(heap, at, count) == 0u || start == end) {
        result.ok = true;
        return result;
    }
    std::vector<uint64_t> ours(count);
    for (uint32_t i = 0u; i < count; ++i) {
        if (!heap.read_u64(array_slot(at.storage, count + 1u + i), ours[i]) ||
            !any_ours_entry(heap, ours[i])) {
            result.ok = true;
            return result;
        }
    }
    uint32_t delegate_handle = 0u;
    const uint64_t resolved_delegate =
        (delegate_obj != 0u && heap.read_u32(at.items + kMapItemsDelegate, delegate_handle))
            ? heap.resolve_handle(delegate_handle)
            : 0u;
    if (resolved_delegate == 0u || resolved_delegate != delegate_obj) {
        result.ok = true;
        return result;
    }

    const uint32_t last = start > end ? count : end;
    const uint32_t wrapped = start > end ? end : 0u;
    if (start >= last || end > count) {
        result.error = "the marker range is outside the list";
        return result;
    }

    std::vector<uint32_t> range;
    range.reserve(static_cast<std::size_t>(last - start) + wrapped);
    for (uint32_t i = start; i < last; ++i)
        range.push_back(i);
    for (uint32_t i = 0u; i < wrapped; ++i)
        range.push_back(i);

    bool changed = false;
    for (const uint32_t index : range) {
        uint64_t current = 0u;
        (void)heap.read_u64(array_slot(at.storage, index), current);
        if (current != ours[index]) {
            if (!heap.set_element(at.storage, index, ours[index])) {
                result.error = "could not restore marker slot after delegate";
                return result;
            }
            uint64_t check = 0u;
            if (!heap.read_u64(array_slot(at.storage, index), check) || check != ours[index]) {
                result.error = "marker slot did not stay after delegate";
                return result;
            }
            changed = true;
        }
    }

    const auto realized = static_cast<uint32_t>(range.size());
    uint32_t row_count = 0u;
    uint64_t rows_ptr = 0u;
    if (!heap.read_u32(at.items + kMapItemsRowCount, row_count) || row_count != realized ||
        !heap.read_u64(at.items + kMapItemsRows, rows_ptr) || rows_ptr == 0u) {
        result.error = "strip descriptors are not readable for realized range";
        return result;
    }

    for (uint32_t relative = 0u; relative < realized; ++relative) {
        const uint32_t index = range[relative];
        uint32_t tmpl = 0u;
        if (!heap.read_u32(ours[index] + kMapEntryWord, tmpl)) {
            result.error = "row template is not readable";
            return result;
        }
        uint32_t before = 0u;
        const bool had_before = read_descriptor_template(heap, rows_ptr, relative, before);
        if (!heap.bind_row(at.items, index, relative, tmpl)) {
            result.error = "row binder failed";
            return result;
        }
        uint32_t after = 0u;
        if (!read_descriptor_template(heap, rows_ptr, relative, after) || after != tmpl) {
            result.error = "marker row did not bind to expected template";
            return result;
        }
        if (!had_before || before != tmpl)
            changed = true;
    }

    result.ok = true;
    result.laid = changed;
    return result;
}

bool map_marker_strip_filled_by(
    const MapRowHeap& heap,
    uint64_t source,
    uint64_t delegate_obj)
{
    StripAt at{};
    if (!read_strip(heap, source, at))
        return false;
    if (title_past(heap, at, at.count) != 0u)
        return false;
    uint32_t delegate_handle = 0u;
    if (delegate_obj == 0u || !heap.read_u32(at.items + kMapItemsDelegate, delegate_handle))
        return false;
    const uint64_t resolved_delegate = heap.resolve_handle(delegate_handle);
    return resolved_delegate != 0u && resolved_delegate == delegate_obj;
}

void map_marker_strip_harvest_classes(
    const MapRowHeap& heap,
    uint64_t source,
    MapStripClasses& classes)
{
    StripAt at{};
    if (!read_strip(heap, source, at))
        return;
    const auto scan_array = [&](uint64_t arr, uint32_t limit) {
        uint32_t arr_len = 0u;
        if (!heap.read_u32(arr + kMapVmArrayLength, arr_len))
            return;
        const uint32_t scan = std::min(limit, std::min(arr_len, 64u));
        for (uint32_t i = 0u; i < scan; ++i) {
            uint64_t elem = 0u;
            if (!heap.read_u64(array_slot(arr, i), elem) || !elem)
                continue;
            uint32_t kind = 0u;
            uint64_t klass = 0u;
            uint64_t bytes = 0u;
            if (!heap.object_info(elem, kind, klass, bytes) || klass == 0u)
                continue;
            if (kind == kMapEntryType && classes.entry == 0u)
                classes.entry = klass;
            else if (kind == kMapGroupType && classes.group == 0u)
                classes.group = klass;
            else if (kind == kMapSubHeadingType && classes.heading == 0u)
                classes.heading = klass;
            else if (kind == kMapSectionType && classes.section == 0u)
                classes.section = klass;
        }
    };
    scan_array(at.storage, at.count);
    const uint64_t title = title_past(heap, at, at.count);
    if (title != 0u) {
        uint32_t title_len = 0u;
        if (heap.read_u32(title + kMapVmArrayLength, title_len))
            scan_array(title, title_len);
    }
}

} // namespace vise::core
