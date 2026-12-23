import test from "node:test";
import assert from "node:assert/strict";
import { drawAggregateBody, parsePallidNetworkSnapshot, parseChainSnapshot } from "../../web/src/chain_renderer.js";

test("aggregate edges keep topology without rendering a Linker segment", () => {
  const edge = "pallidchain:1:2:3:4:12:0";
  assert.equal(parsePallidNetworkSnapshot(edge).bId, 3);
  assert.equal(parseChainSnapshot(edge), null);
});

test("aggregate integrity changes the body from round to an animated detached polygon", () => {
  const bodies = [];
  const ctx = {
    globalAlpha: 1, save() {}, restore() {}, beginPath() { this.points = []; },
    arc() {}, moveTo(x,y) { this.points.push([x,y]); }, lineTo(x,y) { this.points.push([x,y]); },
    closePath() {}, stroke() {}, fill() { bodies.push([this.fillStyle, this.points]); },
  };
  for (const [time, value] of [[0,0], [0,.5], [0,1], [1,1]]) drawAggregateBody(ctx, 20, 19, time, 42, value);
  drawAggregateBody(ctx, 0, 19, 1, 42, 1);
  assert.equal(bodies.length, 4);
  assert.equal(bodies[0][1].length, 0);
  assert.ok(bodies[1][1].length >= 3);
  assert.notEqual(bodies[1][0], bodies[2][0]);
  assert.notDeepEqual(bodies[2][1], bodies[3][1]);
});
