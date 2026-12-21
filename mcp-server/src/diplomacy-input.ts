import { z } from "zod";
import { objectId } from "./protocol.js";

// Exact quotes in a grouped inspect call and direct submissions use the same
// native term bounds. Do not permit an open-ended nested parameter bag.
const tradeKey=z.string().min(1).max(256).refine(v=>Buffer.byteLength(v,"utf8")<=256&&
  Buffer.from(v,"utf8").toString("utf8")===v&&!/[\x00-\x1f\x7f]/u.test(v));
export const proxyAttackers=z.array(z.object({
  country_id:objectId,casus_belli:tradeKey,war_goal:tradeKey
}).strict()).min(1).max(32).refine(a=>new Set(a.map(row=>row.country_id)).size===a.length,
  "Use one goal per distinct proxy attacker.");
const tradeKeys=z.array(tradeKey).min(1).max(256).refine(a=>new Set(a).size===a.length,"Duplicate trade key.");
const tradeIds=z.array(objectId).min(1).max(256).refine(a=>new Set(a).size===a.length,"Duplicate trade object.");
const actionValue=z.string().regex(/^(0|[1-9][0-9]{0,18})$/u)
  .refine(v=>v.length<19||v<="9223372036854775807","Value exceeds the native signed range.");
const resourceTerms=z.record(tradeKey,z.number().int().positive().max(2147483647))
  .refine(v=>Object.keys(v).length<=256,"Too many native resource terms.");
const tradeSide=z.object({
  resources:resourceTerms.optional().describe("One-time transfer in whole resource units."),
  monthly_resources:resourceTerms.optional().describe("Monthly transfer in whole resource units."),
  action_keys:tradeKeys.optional().describe("Ordered script actions from the selected side's actions page."),
  action_value_raw:actionValue.optional().describe("One decimal integer string shared by the side's actions. Use the quoted denominator and bounds."),
  specimen_keys:tradeKeys.optional(),
  system_ids:tradeIds.optional(),leader_ids:tradeIds.optional(),
  fleet_ids:tradeIds.optional().describe("Temporary fleet control requires a nonzero duration_years."),
  sensor_link:z.boolean().optional(),loyalty_change:z.number().int().positive().max(2147483647).optional()
}).strict().refine(s=>s.action_value_raw===undefined||s.action_keys!==undefined,"action_value_raw requires action_keys.");
export const bilateralTrade=z.object({
  duration_years:z.number().int().nonnegative().max(2147483647),
  give:tradeSide.optional().describe("Transfers from the bound empire."),
  receive:tradeSide.optional().describe("Transfers from the contacted empire."),
  replace_deal_id:objectId.optional()
}).strict().refine(d=>[d.give,d.receive].some(side=>side&&(side.sensor_link===true||
  side.loyalty_change!=null||side.action_keys||side.specimen_keys||side.system_ids||side.leader_ids||side.fleet_ids||
  Object.keys(side.resources??{}).length>0||Object.keys(side.monthly_resources??{}).length>0)),
  "Supply a nonempty side of the trade.")
  .refine(d=>d.duration_years>0||(!d.give?.fleet_ids&&!d.receive?.fleet_ids),"Fleet loans require duration_years.");
const federationName=z.string().min(1).max(128).refine(v=>v.trim().length>0&&Buffer.byteLength(v,"utf8")<=128&&
  Buffer.from(v,"utf8").toString("utf8")===v&&!/[\x00-\x1f\x7f]/u.test(v));
export const federationDraft=z.union([
  z.object({type_key:z.string().regex(/^[\x21-\x7E]{1,128}$/),name:federationName}).strict(),
  z.object({}).strict()
]).describe("Founding or a type vote needs the quoted type_key and a name of up to 128 UTF-8 bytes. Use {} only for an existing federation's membership invitation.");
const agreementKey=z.string().min(1).max(256).refine(s=>!s.includes("\0")&&Buffer.byteLength(s,"utf8")<=256);
export const subjectAgreement=z.object({
  agreement_id:objectId.optional().describe("Existing agreement only. Required when renegotiating."),
  agreement_preset:agreementKey.optional().describe("Required for a new agreement. Renegotiation may keep the current preset."),
  discrete_terms:z.record(agreementKey,agreementKey).refine(o=>Object.keys(o).length<=256).optional(),
  resource_terms_raw:z.record(agreementKey,z.number().int().min(-100000).max(100000))
    .refine(o=>Object.keys(o).length<=256).optional().describe("From the overlord's perspective. Positive is tribute, negative a subsidy. 100000 is 100%.")
}).strict();

