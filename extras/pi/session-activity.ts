/**
 * session-activity —— 告诉本地推理服务（basalt 8080 / PolyStrata 8081）这个会话的任务还在不在跑
 *
 * 两个引擎的单槽请求队列都靠这个判断「当前会话的任务还没结束」→ 一直占着 slot，不会因为工具跑很久
 * （sleep / 编译 / 等用户输入）而被别的会话切走（切走要重新 prefill）。
 *
 *   agent_start    → active=true（同时每 20 s 心跳；心跳超过 60 s 没更新就当 idle）
 *   agent_settled  → active=false（含手动停止 event.aborted）→ 60 s 缩短让位窗口开始计时
 *   session_shutdown → active=false
 *
 * 只对本地 provider 发：qwen4-local → :8080，halcyon（兼容旧名 qwen4-turbo）→ :8081（按 models.json 的 baseUrl 判断）。
 * key 从 ~/pi-agent-linux/models.json 对应 provider 的 apiKey 读。
 */
import type { ExtensionAPI } from "@earendil-works/pi-coding-agent";
import * as fs from "node:fs";
import * as os from "node:os";
import * as path from "node:path";

const BEAT_MS = 20000;
const MODELS = path.join(os.homedir(), "pi-agent-linux", "models.json");

type Target = { base: string; key: string };
let providers: Record<string, { baseUrl?: string; apiKey?: string }> = {};
try {
	const j = JSON.parse(fs.readFileSync(MODELS, "utf8"));
	providers = j?.providers ?? {};
} catch {}

function targetFor(ctx: any): Target | null {
	const m = ctx?.model;
	if (!m) return null;
	const p = String(m.provider ?? "");
	const u = String(m.baseUrl ?? "");
	if (p === "qwen4-local" || u.includes(":8080")) {
		const k = String(providers?.["qwen4-local"]?.apiKey ?? "");
		return { base: "http://127.0.0.1:8080", key: k };
	}
	if (p === "halcyon" || p === "qwen4-turbo" || u.includes(":8081")) {
		const k = String(providers?.["halcyon"]?.apiKey ?? providers?.["qwen4-turbo"]?.apiKey ?? "");
		return { base: "http://127.0.0.1:8081", key: k };
	}
	return null;
}

export default function (pi: ExtensionAPI) {
	let beat: ReturnType<typeof setInterval> | null = null;
	let active: { sid: string; target: Target } | null = null;

	const stop = () => {
		if (beat) {
			clearInterval(beat);
			beat = null;
		}
	};

	const post = (t: Target, sid: string, on: boolean) => {
		const headers: Record<string, string> = { "Content-Type": "application/json" };
		if (t.key) headers["Authorization"] = `Bearer ${t.key}`;
		fetch(`${t.base}/v1/session-activity`, {
			method: "POST",
			headers,
			body: JSON.stringify({ session: sid, active: on }),
		}).catch(() => {});
	};

	pi.on("agent_start", async (_event, ctx) => {
		const t = targetFor(ctx);
		if (!t) return;
		const sid = String(ctx?.sessionManager?.getSessionId?.() ?? "");
		if (!sid) return;
		active = { sid, target: t };
		post(t, sid, true);
		stop();
		beat = setInterval(() => post(t, sid, true), BEAT_MS);
		(beat as any).unref?.();
	});

	pi.on("agent_settled", async (_event, ctx) => {
		stop();
		if (active) {
			post(active.target, active.sid, false);
			active = null;
			return;
		}
		const t = targetFor(ctx);
		const sid = String(ctx?.sessionManager?.getSessionId?.() ?? "");
		if (t && sid) post(t, sid, false);
	});

	pi.on("session_shutdown", async (_event, ctx) => {
		stop();
		if (active) {
			post(active.target, active.sid, false);
			active = null;
		}
	});
}
