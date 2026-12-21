import { z } from "zod";

const componentKey=z.string().min(1).max(4096).refine(
  key=>!key.includes("\0")&&Buffer.byteLength(key,"utf8")<=4096,
  "Use an exact ship design component or section key."
);
export const stageChanges={
  slots:z.array(z.object({section_index:z.number().int().min(0).max(255),
    slot_index:z.number().int().min(0).max(511),component_key:componentKey.nullable()}).strict()).max(512).optional(),
  sections:z.array(z.object({section_index:z.number().int().min(0).max(255),section_key:componentKey}).strict()).max(256).optional(),
  core_components:z.array(componentKey).max(256).optional()
};
export const additionalStages=z.array(z.object({
  stage_index:z.number().int().min(0).max(31),...stageChanges
}).strict()).min(1).max(31);

