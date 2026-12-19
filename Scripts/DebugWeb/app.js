"use strict";

const token = location.hash.slice(1);
history.replaceState(null, "", location.pathname);
const el = id => document.getElementById(id);
const domainNames = {
  Camera: "相机", Placement: "建造选位", Combat: "战斗", Melee: "近战", Movement: "移动与骑乘",
  World: "世界", Wildlife: "野兽", Training: "训练兽", Journey: "营地", Terrain: "地形",
  TerrainUI: "地形反馈", Building: "建造", Action: "动作", Inventory: "背包", Economy: "经济",
  Network: "网络", Dash: "疾步", Attributes: "属性", Skill: "技能", Input: "输入",
  Audio: "音量", BuildInput: "连放输入", Crafting: "生产", Harvest: "采集",
  Loot: "掉落", Physics: "物理", Quest: "任务", Vitals: "角色属性"
};
let state, selected, version, fetching = false, sending = false, online = false;
let lastState, conflicted = false, pending = false;
const draft = new Map();
const rowNodes = new Map();
const name = p => domainNames[p.domain] || p.domain;
const group = p => [p.domain, p.policy, p.local].join("|");
const value = p => draft.has(p.key) ? draft.get(p.key) ?? p.baseline : p.value;
const current = () => state?.parameters.find(p => group(p) === selected);
const writable = p => p.local || state.writer;
const valid = (p, n) => Number.isFinite(n) && n >= p.min && n <= p.max && (!p.integer || Number.isInteger(n));
const format = n => Number.isFinite(n) ? String(Number(n.toPrecision(11))) : "待输入";
const changed = p => p.value !== p.baseline;
const timing = p => p.policy === "新世界" ? "下次开服" : p.policy;
const target = p => p.local ? "本机" : "全服";

async function api(path, data) {
  const response = await fetch(path, {
    method: data ? "POST" : "GET",
    headers: {"X-GH-Session": token, "Content-Type": "application/json"},
    body: data ? JSON.stringify(data) : undefined,
    credentials: "omit", cache: "no-store", redirect: "error",
    signal: AbortSignal.timeout(7500)
  });
  const result = await response.json();
  if (response.status === 403) throw Error("当前会话未授权，请从启动器重新打开窗口");
  if (!response.ok) throw Error(result.detail || "请求失败，请核对连接");
  return result;
}

function rowState(p) {
  const node = rowNodes.get(p.key);
  if (!node) return;
  const n = value(p);
  node.classList.toggle("draft", draft.has(p.key));
  node.classList.toggle("changed", changed(p));
  const status = p.policy === "新世界" ? "下次开服 " + format(p.value) + "   ·   本局 " :
    "当前 " + format(p.value) + "   ·   基线 ";
  node.querySelector(".values").textContent = status + format(p.baseline) +
    "   ·   " + (p.integer ? "整数 " : "") + format(p.min) + " – " + format(p.max) + "   ·   步长 " + p.step;
  const locked = !writable(p) || sending;
  const slider = node.querySelector(".slider");
  const exact = node.querySelector(".exact");
  slider.disabled = exact.disabled = locked;
  node.querySelector(".reset").disabled = locked || (!draft.has(p.key) && !changed(p));
  if (document.activeElement !== exact) exact.value = Number.isFinite(n) ? String(n) : "";
  if (document.activeElement !== slider && Number.isFinite(n)) slider.value = n;
}

function changes() {
  const first = current();
  el("changes").replaceChildren();
  if (!draft.size) el("changes").textContent = "修改后自动生效。要设为默认值，请在首端按 F10 并点「保存配置」。";
  let warning = "";
  if (first) {
    for (const [key] of draft) {
      const p = state.parameters.find(item => item.key === key);
      if (!p) { warning = "参数已移除，请放弃草稿。"; continue; }
      const line = document.createElement("div");
      line.className = "diff";
      const title = document.createElement("b");
      title.textContent = p.label;
      line.append(title, format(p.value) + "  →  " + format(value(p)) + " " + p.unit +
        (draft.get(key) === null ? "  恢复基线" : ""));
      el("changes").append(line);
      if (!valid(p, value(p))) warning = p.label + " 超出范围或格式不正确。";
    }
    if (!writable(first)) warning = "当前连接只能修改本机参数。";
    if (draft.size > 64) warning = "单次最多应用 64 项。";
    if (draft.size && (conflicted || version !== first.revision))
      warning = "草稿基于 v" + version + "，当前为 v" + first.revision + "。请先核对差异。";
  }
  el("count").textContent = draft.size + " 项";
  el("warning").textContent = warning;
  el("rebase").hidden = !first || !draft.size || version === first.revision;
  el("discard").disabled = !draft.size || sending;
  el("refresh").disabled = fetching || sending || !token;
  for (const button of el("groups").children)
    button.disabled = sending || (draft.size > 0 && button.dataset.group !== selected);
  if (sending) el("warning").textContent = "正在等待确认…";
  return online && !sending && draft.size && !warning;
}

function edit(p, n) {
  if (sending || !writable(p)) return;
  if (!draft.size) version = p.revision;
  if (n === p.value || (n === null && !changed(p))) draft.delete(p.key);
  else draft.set(p.key, n);
  if (!draft.size) conflicted = false;
  rowState(p);
  changes();
}

function parameter(p) {
  const row = el("parameter").content.firstElementChild.cloneNode(true);
  rowNodes.set(p.key, row);
  row.querySelector("strong").textContent = p.label;
  row.querySelector("code").textContent = p.key;
  row.querySelector(".unit").textContent = p.unit;
  const slider = row.querySelector(".slider");
  const exact = row.querySelector(".exact");
  for (const input of [slider, exact]) {
    input.addEventListener("change", submit);
    input.min = p.min;
    input.max = p.max;
    input.setAttribute("aria-label", p.label + (input === exact ? " 精确值" : " 滑块"));
  }
  slider.step = p.step;
  slider.addEventListener("input", () => edit(p, slider.valueAsNumber));
  exact.addEventListener("input", () => edit(p, exact.valueAsNumber));
  row.querySelector(".reset").addEventListener("click", () => { edit(p, null); submit(); });
  rowState(p);
  return row;
}

function render() {
  if (!state) return;
  const filter = el("search").value.trim().toLowerCase();
  const byGroup = new Map();
  for (const p of state.parameters) {
    if (el("modified").checked && !changed(p) && !draft.has(p.key)) continue;
    if (![p.key,p.label,p.policy,name(p),target(p)].join(" ").toLowerCase().includes(filter)) continue;
    if (!byGroup.has(group(p))) byGroup.set(group(p), []);
    byGroup.get(group(p)).push(p);
  }
  if (!byGroup.has(selected) && !draft.size) {
    const camera = [...byGroup.keys()].find(g => g.startsWith("Camera|"));
    selected = camera || byGroup.keys().next().value;
  }
  el("groups").replaceChildren();
  for (const [id, list] of byGroup) {
    const button = document.createElement("button");
    button.dataset.group = id;
    button.setAttribute("aria-pressed", String(id === selected));
    button.textContent = name(list[0]);
    const count = document.createElement("span");
    count.textContent = timing(list[0]) + " · " + list.length;
    button.append(count);
    button.addEventListener("click", () => { selected = id; render(); });
    el("groups").append(button);
  }
  const p = current();
  const list = byGroup.get(selected) || [];
  el("scope").textContent = p ? target(p) + "   /   " + timing(p) + "   /   v" + p.revision : "";
  el("title").textContent = p ? name(p) : "没有匹配项";
  el("help").textContent = !list.length ? "更换关键词或清除筛选后重试。" :
    p.policy === "新世界" ? "当前世界保持原样。在首端 F10 窗口保存配置后，下次开服生效。" :
    p.local ? "当前调整仅影响本机。松开滑块或确认输入即生效。" :
    "松开滑块或确认输入后自动提交。专服确认后同步到各端，已有操作按原快照结算。";
  rowNodes.clear();
  el("rows").replaceChildren(...list.map(parameter));
  el("metadata").textContent = "种子 " + (state.seed ?? "—") + "   ·   共 " + state.parameters.length + " 项";
  changes();
}

function receipt(reply) {
  if (reply?.status)
    el("receipt").textContent = (reply.request ? "#" + reply.request + "   " : "") +
      reply.status + "  " + (reply.detail || "");
}

async function refresh(force = false) {
  if (!token || fetching || sending) return;
  if (!force && (document.hidden || el("rows").contains(document.activeElement))) return;
  fetching = true;
  changes();
  try {
    const next = await api("/api/state");
    if (!next.session || !Array.isArray(next.parameters)) throw Error("等待专服下发参数…");
    online = true;
    el("connection").className = "connected";
    el("connection").textContent = next.writer ? "●  已连接    本机与全服可修改" : "●  已连接    仅本机可修改";
    const text = JSON.stringify(next);
    if (force || (lastState !== text && !el("rows").contains(document.activeElement))) {
      if (state && state.session !== next.session) {
        draft.clear();
        conflicted = false;
        el("receipt").textContent = "会话已更新，旧草稿已清除。";
      }
      state = next;
      lastState = text;
      if (next.last?.request) receipt(next.last);
      render();
    }
  } catch (error) {
    online = false;
    el("connection").className = "";
    el("connection").textContent = error.message;
  } finally {
    fetching = false;
    changes();
    if (pending) { pending = false; submit(); }
  }
}

el("discard").onclick = () => { pending = false; draft.clear(); conflicted = false; render(); };
el("rebase").onclick = () => { version = current().revision; conflicted = false; submit(); };
el("refresh").onclick = () => refresh(true);
async function submit() {
  if (!changes()) return;
  if (fetching) { pending = true; return; }
  sending = true;
  render();
  let result;
  try {
    result = await api("/api/apply", {base: version, values: Object.fromEntries(draft)});
    if (["Applied", "Unchanged"].includes(result.status)) draft.clear();
    conflicted = result.status === "Stale";
  } catch (error) {
    result = {status: "未确认", detail: error.message};
  }
  sending = false;
  await refresh(true);
  render();
  receipt(result);
}
el("search").oninput = render;
el("modified").onchange = render;
if (token) {
  refresh();
  setInterval(refresh, 1400);
} else {
  el("connection").textContent = "请从本局启动器打开调试窗口";
  changes();
}
