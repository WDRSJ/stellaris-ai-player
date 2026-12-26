import { isDeepStrictEqual } from "node:util";

type Row = Record<string, unknown>;
const record = (value: unknown): value is Row =>
  !!value && typeof value === "object" && !Array.isArray(value);
// A model must be able to paste a continuation or a native argument object
// directly into the next call, including any list of conditions or clauses.
const executable = /^(?:next(?:_|$)|resume(?:_|$)|.+_(?:next|lookup)$|(?:.+_)?(?:arguments|params|parameters)$|input_schema$|follow_up$)/;

type Packed = Row & {
  table: 1; fields: string[]; rows: unknown[][]; common?: Row; by?: "capability";
};
// An already encoded row may itself contain a list of similar objects such
// as cost and refund. Treat the table as one value if it crosses layers.
function packed(value: Row): value is Packed {
  if (value.table !== 1) return false;
  const {fields, rows, common, by} = value;
  if (!Array.isArray(fields) || !Array.isArray(rows) || rows.length < 2 ||
      !fields.every(key => typeof key === "string") || (common !== undefined && !record(common)) ||
      !rows.every(row => Array.isArray(row) && row.length === fields.length) ||
      Object.keys(value).some(k => !["table","fields","rows","common","by"].includes(k))) return false;
  const names = new Set(fields);
  if (names.size !== fields.length) return false;
  for (const key of Object.keys(common ?? {})) {
    if (names.has(key) || key === "extra") return false;
    names.add(key);
  }
  if (by !== undefined) {
    if (by !== "capability") return false;
    const index = fields.indexOf(by);
    if (index < 0 || !rows.every(row => typeof row[index] === "string") ||
        new Set(rows.map(row => row[index])).size !== rows.length) return false;
  }
  const extra = fields.indexOf("extra");
  return extra < 0 || (extra === fields.length - 1 && rows.every(row =>
    record(row[extra]) && Object.keys(row[extra]).every(key => !names.has(key))));
}

// The bridge often serializes alphabetically. Put the identity next to
// each row's name and availability, ahead of arguments and long tooltips.
function priority(key: string): number {
  if (/^(?:id|capability|action|event_token|operation_id|option_index|[a-z]+_id)$/.test(key)) return 0;
  if (/^(?:(?:construction|tech|tradition|resource|district|design|agenda)_)?key$/.test(key)) return 1;
  if (/^(?:(?:localized|display)_)?name$/.test(key)) return 2;
  if (/^(?:can_submit|selectable|status|available|availability_state|replacement_eligible|native_valid)$/.test(key)) return 3;
  if (/^(?:arguments|description|native_tooltip)$/.test(key)) return 5;
  return 4;
}

// A table is only a wire encoding. Select fields, compare revisions and page the
// ordinary objects before calling this. Never sort rows or conflate absent/null.
function table(items: unknown[], by?: "capability"): unknown {
  if (items.length < 2 || !items.every(record)) return items;
  const first = items[0];
  const shared: [string, unknown][] = [];
  const columns: string[] = [];
  const dense = new Set<string>();
  for (const key of Object.keys(first)) {
    if (first[key] === undefined ||
        !items.every(item => Object.hasOwn(item, key) && item[key] !== undefined)) continue;
    dense.add(key);
    if (items.every(item => isDeepStrictEqual(item[key], first[key]))) shared.push([key, first[key]]);
    else columns.push(key);
  }
  if (!dense.size || items.some(item => Object.hasOwn(item, "extra"))) return items;
  columns.sort((a, b) => priority(a) - priority(b));

  const extras = items.map(item => Object.entries(item).filter(([key, value]) =>
    !dense.has(key) && value !== undefined));
  const hasExtra = extras.some(pairs => pairs.length > 0);
  const rows = items.map((item, i) => {
    const row = columns.map(key => item[key]);
    if (hasExtra) row.push(Object.fromEntries(extras[i]));
    return row;
  });
  const packed = {
    table: 1, ...(by ? {by} : {}),
    ...(shared.length ? {common: Object.fromEntries(shared)} : {}),
    fields: hasExtra ? [...columns, "extra"] : columns,
    rows,
  };
  return Buffer.byteLength(JSON.stringify(packed)) < Buffer.byteLength(JSON.stringify(items)) ? packed : items;
}

function encode(value: unknown, field = "", parent = ""): unknown {
  if (executable.test(field)) return value;
  if (Array.isArray(value)) return table(value.map(item => encode(item)));
  if (!record(value) || packed(value)) return value;
  const entries = Object.entries(value).map(([key, cell]) =>
    [key, key === "events" && value.next_wait ? cell : encode(cell, key, field)] as const);
  // These two directories use a method name as a map key, not a field in
  // the native record. Explicitly mark that distinction on the wire.
  if ((field === "action_capabilities" || (field === "actions" && parent === "p0")) &&
      entries.length > 1 && entries.every(([, item]) => record(item) && !Object.hasOwn(item, "capability"))) {
    const indexed = table(entries.map(([capability, item]) => ({capability, ...item as Row})), "capability");
    if (record(indexed) && Buffer.byteLength(JSON.stringify(indexed)) < Buffer.byteLength(JSON.stringify(value)))
      return indexed;
  }
  return Object.fromEntries(entries);
}

// Wire format: merge common into each row, zip fields to the cells and
// spread the optional trailing extra object. by names the key of a map.
export function decisionTables<T>(value: T): T {
  return encode(value) as T;
}

function expandEntries(value: Row): Row {
  return Object.fromEntries(Object.entries(value).map(([key, cell]) =>
    [key, key === "events" && value.next_wait ? cell : expand(cell, key)]));
}

function expand(value: unknown, field = ""): unknown {
  if (executable.test(field)) return value;
  if (Array.isArray(value)) return value.map(item => expand(item));
  if (!record(value)) return value;
  if (!packed(value)) return expandEntries(value);
  const {fields, rows, common, by} = value;
  const items: Row[] = rows.map(cells => {
    const {extra, ...plain} = Object.fromEntries(fields.map((key, i) => [key, cells[i]]));
    return expandEntries({...common, ...plain, ...(record(extra) ? extra : {})});
  });
  if (by === undefined) return items;
  return Object.fromEntries(items.map(({capability, ...item}) => [capability as string, item]));
}

// Apply revision deltas and object paths to this expanded form, never to
// the positions of compressed cells. JSON values and source order survive.
export function expandDecisionTables<T>(value: T): T {
  return expand(value) as T;
}
