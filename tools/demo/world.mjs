import {execFileSync} from "node:child_process";
import {mkdirSync,readFileSync,statSync,writeFileSync} from "node:fs";
import {resolve,join} from "node:path";
import {fileURLToPath} from "node:url";
import "../../web/src/world_demo_codec.js";

const [action,input,output] = process.argv.slice(2);
const root = fileURLToPath(new URL("../../",import.meta.url));
const limit = 128 * 1024 * 1024 + 64;
function render(text,path) {
  const tape = openWorldDemo(text);
  const read = name => readFileSync(new URL(name,import.meta.url),"utf8");
  const html = read("world.html")
    .replace('<link rel="stylesheet" href="../../web/replay.css">',()=>"<style>"+read("../../web/replay.css")+"</style>")
    .replace('<script src="../../web/src/world_demo_codec.js"></script>',()=>"<script>"+read("../../web/src/world_demo_codec.js")+"</script>")
    .replace("/*EMBED*/",()=>"load("+JSON.stringify(text).replaceAll("<","\\u003c")+");");
  writeFileSync(path,html,{flag:"wx"});
  console.log(tape.name,tape.times.length,"frames",tape.markers.length,"markers",resolve(path));
}
const scenarios = new Map([
  ["builders", ["NativeBuilderGardenDemo", "native-builders", "native-builders"]],
  ["mobs", ["MobContentGardenDemo", "native-mobs", "native-mobs"]],
  ["orbit", ["PetalContentOrbitDemo", "petal-orbit", "petal-orbit"]],
  ["control", ["ModePackTeamControlDemo", "control", "control"]],
  ["sample", ["WorldDemoRecordsWholeWorld", "garden", "world"]],
  ["missile", ["MagicMissileContinuousFireDemo", "magic-missile", "magic-missile"]],
  ["missile-load", ["MissileLoadDemo", "missile-load", "missile-load"]],
  ["healing", ["HealingGrowthDemo", "healing", "healing"]],
  ["eye", ["MagicEyeMovementDemo", "magic-eye", "magic-eye"]],
]);
if (scenarios.has(action) && input && output) {
  const [scenario,recording,preview] = scenarios.get(action);
  const log = execFileSync(resolve(input),[scenario],{
    cwd:root,encoding:"utf8",timeout:90000,maxBuffer:32*1024*1024,windowsHide:true,
    env:{...process.env,FBT_WORLD_TRACE:"1"}
  });
  const text = log.split(/\r?\n/).filter(s=>s.startsWith("FBT_WORLD ")).map(s=>s.slice(10)).join("\n")+"\n";
  openWorldDemo(text);
  mkdirSync(output,{recursive:true});
  writeFileSync(join(output,recording+".fbtdemo"),text,{flag:"wx"});
  render(text,join(output,preview+".html"));
} else if (action === "view" && input && output) {
  if (statSync(input).size>limit) throw Error("Demo too large");
  render(readFileSync(input,"utf8"),output);
} else throw Error("Usage: builders|mobs|orbit|control|sample|missile|missile-load|eye|healing <runtime-tests> <directory> | view <demo> <html>");
