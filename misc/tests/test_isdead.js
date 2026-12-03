const assert = require("node:assert");

const main = async () => {
  const crabActorId = 0xDC558;

  let onDeathCalledWith = null;
  let onRespawnCalledWith = null;

  mp.onDeath = (actorId, killerId) => {
    onDeathCalledWith = { actorId, killerId };
  };

  mp.onRespawn = (actorId) => {
    onRespawnCalledWith = { actorId };
  };

  // the deaths: a game-file actor's body
  // keeps to one clock, its cell's host's engine's (ADR-095 decision 1): it
  // lies until its cell's reset, never by the server's own clock nor the
  // per-actor spawnDelay, which times players alone. The reset's stand-up is
  // the fate's own path, which the respawnFated lever runs
  mp.set(crabActorId, "spawnDelay", 0);

  assert.deepEqual(onDeathCalledWith, null);
  assert.deepEqual(onRespawnCalledWith, null);
  assert.strictEqual(mp.get(crabActorId, "isDead"), false);

  // variant 1
  // mp.callPapyrusFunction("method", "Actor", "DamageActorValue",
  //   { type: "form", desc: mp.getDescFromId(crabActorId) },
  //   ["Health", 1000]
  // );

  // variant 2
  mp.set(crabActorId, "isDead", true);

  assert.deepEqual(onDeathCalledWith, { actorId: crabActorId, killerId: 0 });
  assert.deepEqual(onRespawnCalledWith, null);
  assert.strictEqual(mp.get(crabActorId, "isDead"), true);

  // the server's ticks stand nothing
  await new Promise((resolve) => setTimeout(resolve, 2500));

  assert.deepEqual(onDeathCalledWith, { actorId: crabActorId, killerId: 0 });
  assert.deepEqual(onRespawnCalledWith, null);
  assert.strictEqual(mp.get(crabActorId, "isDead"), true);

  // the stand-up its cell's reset makes
  mp.set(crabActorId, "respawnFated", true);

  assert.deepEqual(onRespawnCalledWith, { actorId: crabActorId });
  assert.strictEqual(mp.get(crabActorId, "isDead"), false);
};

main().then(() => {
  console.log("Test passed!");
  process.exit(0);
}).catch((err) => {
  console.log("Test failed!")
  console.error(err);
  process.exit(1);
});
