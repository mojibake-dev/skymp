// A claim's message by its purpose (src/services/services/claimRules.ts claimMessage).
import { test } from "node:test";
import * as assert from "node:assert/strict";
import { CLAIM_CRIME, CLAIM_LEAD, CLAIM_MOUNT, CLAIM_SCENE, claimMessage } from "../src/services/services/claimRules";

const shape = (m: any) => [m.claim, m.purpose, m.quest, m.package, m.scene, m.why, m._refrId];

test("a lead names its quest and package, and its release its why; a scene its quest and scene; a crime's witness no form; a mount no form", () => {
    // MS13 0x39645's lead on Camilla from her travel package 0x2e4cc, its release with why 2
    assert.deepEqual(shape(claimMessage(41, true, { purpose: CLAIM_LEAD, quest: 0x39645, package: 0x2e4cc })), [true, 1, 0x39645, 0x2e4cc, undefined, undefined, 41]);
    assert.deepEqual(shape(claimMessage(41, false, { purpose: CLAIM_LEAD, quest: 0x39645, package: 0x2e4cc }, 2)), [false, 1, 0x39645, 0x2e4cc, undefined, 2, 41]);
    // 0x38386's scene 0x3839b on Lucan
    assert.deepEqual(shape(claimMessage(40, true, { purpose: CLAIM_SCENE, quest: 0x38386, scene: 0x3839b })), [true, 2, 0x38386, undefined, 0x3839b, undefined, 40]);
    // the market guard as a crime's witness
    assert.deepEqual(shape(claimMessage(12, true, { purpose: CLAIM_CRIME })), [true, 4, undefined, undefined, undefined, undefined, 12]);
    // the stables' horse, mounted: no form; its release the same
    assert.deepEqual(shape(claimMessage(0x68d74, true, { purpose: CLAIM_MOUNT })), [true, 5, undefined, undefined, undefined, undefined, 0x68d74]);
    assert.deepEqual(shape(claimMessage(0x68d74, false, { purpose: CLAIM_MOUNT })), [false, 5, undefined, undefined, undefined, undefined, 0x68d74]);
});
