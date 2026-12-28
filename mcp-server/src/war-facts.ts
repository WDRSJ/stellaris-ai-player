// Native ballot, observed war and participation are separate facts. Share
// these names across compact reads, original orders, paired and batch receipts.
export const warReceiptFields = [
  "war_invitation","proposal_date_hours_raw","timeout_hours_raw","recorded_vote","voter_id",
  "war_id","war_started","start_day","war_goal","casus_belli","attacker_war_goal","attacker_country_id",
  "invited_attacker_ids","joined_invited_ids","invited_not_observed_ids","all_invited_joined",
  "invitation_reason","invitation_state","invitation_dispatch_confirmed","invitation_ballot_id",
  "invitation_vote_state","invitation_source","invitation_start_hours_raw","invitation_deadline_hours_raw",
  "invitation_supported_ids","invitation_rejected_ids","invitation_pending_ids","invitation_expired_ids",
  "invitation_unanswered_ids"
];
export const visibleWarFields = new Set([
  ...warReceiptFields,"our_side","attackers","defenders","participant_scope","defender_war_goal",
  "attacker_war_exhaustion_raw","defender_war_exhaustion_raw","attacker_force_peace","defender_force_peace",
  "attacker_territory_occupation","defender_territory_occupation","participants"
]);
