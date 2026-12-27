import { isDeepStrictEqual } from "node:util";
import { expandDecisionTables, receiptFieldNames } from "./response-page.js";

type Row = Record<string, unknown>;
const record = (value: unknown): value is Row =>
  !!value && typeof value === "object" && !Array.isArray(value);
const names = (list: string) => new Set(list.trim().split(/\s+/));
const bytes = (item: unknown) => Buffer.byteLength(JSON.stringify(item));

// A query can succeed while its order has failed or is still pending. Keep
// both statuses distinct. Absence is never converted to false, zero or paid.
const diagnostics = names(`
  reason message error rejection_reason unavailable_reason failure_reason unavailable_component check_readiness
  do_not_retry deduplicated response_incomplete readback_required recovery_required stage same_writer_submission_verified
  partial_execution failure_stage outcome_unknown history_gap resync_required stop_requested
  requires_confirmation writes_allowed
`);
const core = names(`
  method action status operation_status operation_phase lifecycle_phase accepted accepted_date submitted_date
  submitted executed native_valid native_accepted native_command_returned execution_stage execution_track
  execution_verified readback_confirmed completed observed completion_basis confirmation_scope
  control_version sequence prior_pair applied_turn peer_applied_turn peer_executed released_turn
  peer_released_turn release_turn native_finish_step control_released mask native_ai_suppressed
  order_id native_order_id native_order_present native_order_active queue_id queue_item_id
  queue_item_matched queue_item_missing queue_item_cancelled queue_length queued queue_delivery_conflict prior_orders_replaced
  delivered charged refunded charge_count charge_pending charge_matches_quote quoted_amounts_match charge_window
  payment_step late_readback_eligible cost_complete cost_scope
  cost_raw requested_cost_raw charge_raw refund_raw refund_status reserved_resources_raw
  stockpile_delta_raw unquoted_delta_raw debit_raw credit_raw credit_received fee_raw
  refund_matches_reserved refund_matches_debit resource_changes resource_key currency_key
  scale raw_scale raw_per_unit point_scale progress_raw last_progress_raw progress_needed_raw
  area tech_key current_tech_key pending_tech_key selection_attributed slot_state
  cancellation_attempted replacement_requested points_readback_complete slot_busy slot_status from to
  cancel_confirmed_turn expected_current_tech_key final_slot_state old_saved_after_cancel_raw
  stored_before_raw stored_after_cancel_raw saved_after_raw stored_after_raw
  proposal_id proposal_state proposal_accepted response_submitted effect_observed
  event last_event event_instance_id option_index astral_rift_id site_stage spy_stage event_resolution_active
  refresh_event_token dialog_step selection_kind native_deadline_game_hour
  site_selection_next site_selection_lookup spy_selection_next spy_selection_lookup
  reinforcement_item_count queued_reinforcements_remaining reinforcement_deliveries_witnessed
  country_id colony_id planet_id fleet_id ship_id design_id new_design_id target_country_id target_system_id
  construction_key construction_type original_operation_id cancel_operation_id trade_id tradition_key
  decision_key edict_key leader_id position_id agenda_key selected_agenda_key
`);
const optional = names(`
  hint native_explanation native_order_ids queue_mode earliest_execution_date work_done work_required
  estimated_days progress progress_date amount trade_side price
  resource_deficit cost_incomplete_reasons before after changes replaced previous_location_type
  stored_raw saved_before_raw current_points points_at_request points_before_cancel points_after_selection
  fleet_results reinforcement_deliveries order_token confirmed_count unconfirmed_count step hours
  army_id ship_ids group_key option_key building_key template_id envoy_id additional_finisher_key
  release_readback response_retry control_mode assigned_envoy_id zone_slot_id zone_slot_index
  queue_source delivery_observer queue_departure_date pre_submit_queue_readable
  event_kind script_key preselection_deferred preselection_released
  active_cancellation_supported in_candidate_pool queue_another
`);
const outcome = /_(?:confirmed|verified|preserved|observed|attributed|returned|executed|conflict)$/;
// A research switch has two native executions on distinct turns. The
// outer operation can be pending or failed after a successful cancellation.
const stageEvidence = names(`
  operation_id method status submitted source sequence host_executed peer_executed execution_verified
  readback_confirmed cancellation_confirmed selection_confirmed area tech_key slot points_preserved
  progress_raw saved_raw queued_raw stored_raw saved_after_raw stored_after_raw before_count after_count
  reason failure_reason error message
`);

// A soft target for secondary details only. Critical outcomes and native
// refusal text remain whole, even for a wide MOD cost or a partial execution.
function facts(op: Row, parent?: Row): Row {
  const output: Row = {};
  const detail: [string, unknown][] = [];
  for (const [key, value] of Object.entries(op)) {
    if (value === undefined || key === "operation_id" ||
        (parent && Object.hasOwn(parent, key) && isDeepStrictEqual(parent[key], value))) continue;
    if (diagnostics.has(key) || core.has(key) || outcome.test(key))
      output[key === "status" && !parent ? "operation_status" : key] = value;
    else if (optional.has(key) || receiptFieldNames.has(key))
      detail.push([key, value]);
  }
  if (!parent) {
    // The batch already supplies an order lookup. A denial can carry
    // ready-to-use refresh queries or the exact budget shortfall instead.
    if (record(op.follow_up) && (op.submitted === false || op.operation_phase === "rejected" ||
        record(op.follow_up.cancellation_lookup))) output.follow_up = op.follow_up;
    if (record(op.arguments) && op.action == null && op.arguments.action != null)
      output.arguments = {action: op.arguments.action};
    for (const key of ["cancel_stage", "selection_stage"]) {
      const stage = op[key];
      if (record(stage))
        output[key] = Object.fromEntries(Object.entries(stage).filter(([field]) => stageEvidence.has(field)));
      else if (stage === null) output[key] = null;
    }
    for (const key of ["last_readback", "effect"]) {
      const observation = op[key];
      if (!record(observation)) continue;
      if (observation.operation_id != null && observation.operation_id !== op.operation_id) continue;
      const different = facts(observation, op);
      if (Object.keys(different).length) output[key] = different;
    }
  }
  let available = (parent ? 480 : 1024) - bytes(output);
  for (const [key, value] of detail) {
    const cost = bytes({[key]: value});
    if (cost > available) {
      output.more_receipt_fields = true;
      continue;
    }
    output[key] = value;
    available -= cost;
  }
  return output;
}

/** Extract a single original order from a write or get_control_state.
 * The caller supplies the envelope status, operation ID and lookup route.
 * Never associate the first visible order with a different requested ID. */
export function receiptFacts(value: Row, operationId: string): Row {
  const data = record(value.data) ? value.data : value;
  const list = record(data.operations) && data.operations.table === 1
    ? expandDecisionTables<unknown>(data.operations) : data.operations;
  const originals = [data.operation, ...(Array.isArray(list) ? list : [])]
    .filter((entry): entry is Row => record(entry) && !!operationId && entry.operation_id === operationId);
  if (operationId && data.operation_id === operationId) {
    if (originals.length) {
      // P0 get_control_state puts status="ok" on the lookup itself, even
      // for a pending/rejected order. The ledger row owns the order status.
      const {status, method, ...envelope} = data;
      originals.push(envelope);
    } else if (data.operation_count !== 0 && !record(data.operation) &&
               (!Array.isArray(list) || data.operation_phase != null)) {
      originals.push(data);
    }
  }

  if (!originals.length) {
    // Preflight refusals can lack an ID. Keep their actual reason and any
    // explicit submitted flag without treating them as a native order.
    const unbound = data.operation_id == null && data.operation == null && !Array.isArray(list);
    const details = Object.fromEntries(Object.entries(data).filter(([key]) =>
      diagnostics.has(key) || key === "hint" || (unbound && (key === "submitted" || key === "follow_up"))));
    return {operation_in_reply: false, ...details};
  }

  const result = facts(originals[0]);
  const conflicts: Row[] = [];
  for (const other of originals.slice(1)) {
    const differences: Row = {};
    for (const [key, item] of Object.entries(facts(other))) {
      if (!Object.hasOwn(result, key)) result[key] = item;
      else if (!isDeepStrictEqual(result[key], item)) differences[key] = item;
    }
    if (Object.keys(differences).length) conflicts.push(differences);
  }
  if (conflicts.length) result.other_receipt_values = conflicts;
  if (data.operation_id == null) {
    for (const key of diagnostics) if (Object.hasOwn(data, key) && !Object.hasOwn(result, key))
      result[key] = data[key];
  }
  return result;
}
