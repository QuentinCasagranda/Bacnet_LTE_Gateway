/* Etat côté navigateur */
const openDevices = new Set();      // devices dépliés (conservés lors d'un refresh)
const objectsCache = new Map();     // device_id -> liste d'objets déjà reçue
let devicesCache = [];
const propertyCache = new Map();    // "device/type/instance" -> { name, value }
const scheduleNames = new Map();    // "device/instance" -> nom du schedule

/* Petit helper : crée un élément sans jamais passer par innerHTML */
function el(tag, props = {}, ...children) {
	const node = Object.assign(document.createElement(tag), props);
	node.append(...children);
	return node;
}

async function api(url, options) {
	const response = await fetch(url, options);
	if (!response.ok) throw new Error(`${url} -> ${response.status}`);
	return response;
}

/* ---------- Uptime ---------- */
async function fetchUptime() {
	try {
		const ms = await (await api("/uptime")).json();
		const s = Math.floor(ms / 1000);
		const h = Math.floor(s / 3600), m = Math.floor((s % 3600) / 60);
		document.getElementById("uptime").textContent =
			`Uptime : ${h} h ${String(m).padStart(2, "0")} min ${String(s % 60).padStart(2, "0")} s`;
	} catch (e) { console.error(e.message); }
}

/* ---------- Nom + valeur d'un objet ---------- */
function formatValue(v) {
	return Number.isInteger(v) ? String(v) : Number(v).toFixed(2);
}

function showProperty(chip, instance, prop) {
	chip.textContent = `${instance} · ${prop.name} = ${formatValue(prop.value)}`;
	chip.title = prop.name;
}

async function fetchProperty(deviceId, type, instance, chip) {
	const key = `${deviceId}/${type}/${instance}`;
	chip.textContent = `${instance} · …`;
	try {
		const params = new URLSearchParams({ device_id: deviceId, object_type: type, object_instance: instance });
		const prop = await (await api(`/bacnet/network/object/property?${params}`)).json();
		propertyCache.set(key, prop);
		showProperty(chip, instance, prop);
	} catch (e) {
		console.error(e.message);
		chip.textContent = `${instance} · ?`;
	}
}

function objectChip(deviceId, type, instance, group) {
	const chip = el("button", { type: "button", className: "chip" }, String(instance));
	const cached = propertyCache.get(`${deviceId}/${type}/${instance}`);
	if (cached) showProperty(chip, instance, cached);
	chip.addEventListener("click", async () => {
		await fetchProperty(deviceId, type, instance, chip);
		if (WRITABLE_TYPES.has(type)) openEditor(group, deviceId, type, instance, chip);
	});
	return chip;
}

/* ---------- Ecriture de la Present_Value ---------- */
/* Les entrées (analog-input, ...) ne sont inscriptibles qu'en out-of-service : on les exclut */
const WRITABLE_TYPES = new Set([
	"analog-output", "analog-value",
	"binary-output", "binary-value",
	"multi-state-output", "multi-state-value",
]);

/* Champ de saisie adapté au type d'objet */
function valueInput(type, current) {
	if (type.startsWith("binary")) {
		const select = el("select", { className: "value" },
			el("option", { value: "inactive" }, "inactive (0)"),
			el("option", { value: "active" }, "active (1)"));
		select.value = Number(current) ? "active" : "inactive";
		return select;
	}
	const input = el("input", { type: "number", className: "value", required: true });
	if (type.startsWith("multi-state")) { input.min = 1; input.step = 1; }
	else input.step = "any";
	if (current !== undefined) input.value = current;
	return input;
}

function closeEditor(group) {
	group.querySelector(".editor, .schedule-view")?.remove();
}

function openEditor(group, deviceId, type, instance, chip) {
	closeEditor(group);
	const prop = propertyCache.get(`${deviceId}/${type}/${instance}`);
	const input = valueInput(type, prop?.value);
	const priority = el("select", { className: "priority", title: "Priorité d'écriture" },
		...Array.from({ length: 16 }, (_, i) => el("option", { value: i + 1 }, `P${i + 1}`)));
	priority.value = "16";
	const status = el("span", { className: "status" });
	const submit = el("button", { type: "submit" }, "Écrire");
	const cancel = el("button", { type: "button" }, "Annuler");

	const form = el("form", { className: "editor" },
		el("span", { className: "target" }, `${type} ${instance}${prop ? ` · ${prop.name}` : ""}`),
		input, priority, submit, cancel, status);

	cancel.addEventListener("click", () => closeEditor(group));
	form.addEventListener("submit", async ev => {
		ev.preventDefault();
		submit.disabled = true;
		status.className = "status";
		status.textContent = "Envoi…";
		try {
			await api("/bacnet/network/object/write", {
				method: "POST",
				body: JSON.stringify({
					device_id: deviceId, object_type: type, object_instance: instance,
					value: String(input.value), priority: Number(priority.value),
				}),
			});
			status.textContent = "Envoyé, vérification…";
			await confirmWrite(deviceId, type, instance, chip, input.value, status);
		} catch (e) {
			console.error(e.message);
			status.className = "status error";
			status.textContent = errorText(e.message);
		} finally {
			submit.disabled = false;
		}
	});

	group.append(form);
	input.focus();
}

function errorText(message) {
	if (message.endsWith("400")) return "Valeur ou paramètres invalides.";
	if (message.endsWith("404")) return "Appareil ou objet introuvable.";
	if (message.endsWith("503")) return "File d'écriture pleine, réessayez.";
	return "Échec de l'écriture.";
}

/* La passerelle ne met son cache à jour qu'en relisant l'appareil :
 * on relance une lecture puis on interroge la valeur jusqu'à la voir changer. */
async function confirmWrite(deviceId, type, instance, chip, written, status) {
	const expected = type.startsWith("binary") ? (written === "active" ? 1 : 0) : Number(written);
	try { await api("/bacnet/network/objects/read", { method: "POST", body: JSON.stringify({ device_id: deviceId }) }); }
	catch (e) { console.error(e.message); }   // si une lecture est déjà en cours, elle suffit

	for (let attempt = 0; attempt < 8; attempt++) {
		await new Promise(r => setTimeout(r, 1000));
		await fetchProperty(deviceId, type, instance, chip);
		const prop = propertyCache.get(`${deviceId}/${type}/${instance}`);
		if (prop && Math.abs(Number(prop.value) - expected) < 1e-3) {
			status.className = "status ok";
			status.textContent = "Valeur écrite ✓";
			return;
		}
	}
	status.className = "status error";
	status.textContent = "Valeur inchangée : écriture refusée par l'appareil, ou priorité plus forte active.";
}

/* ---------- Schedules : vue agenda de la semaine ---------- */
const DAYS = ["Lun", "Mar", "Mer", "Jeu", "Ven", "Sam", "Dim"];   // ordre BACnet : 0 = lundi
const TAG_NULL = 0, TAG_BOOLEAN = 1, TAG_REAL = 4;
const SLOT_COLORS = 5;

function hhmm(minutes) {
	return `${String(Math.floor(minutes / 60)).padStart(2, "0")}:${String(minutes % 60).padStart(2, "0")}`;
}

function formatScheduleValue(tv) {
	if (tv.tag === TAG_BOOLEAN) return tv.value ? "actif" : "inactif";
	if (tv.tag === TAG_REAL) return formatValue(tv.value);
	return String(tv.value);
}

function scheduleChip(deviceId, instance, group) {
	const chip = el("button", { type: "button", className: "chip" }, String(instance));
	const name = scheduleNames.get(`${deviceId}/${instance}`);
	if (name) { chip.textContent = `${instance} · ${name}`; chip.title = name; }
	chip.addEventListener("click", () => openSchedule(group, deviceId, instance, chip));
	return chip;
}

/* Une colonne par jour ; chaque plage dure jusqu'à la suivante (ou minuit).
 * Une entrée NULL rend la main (relinquish) : pas de bloc jusqu'à la suivante. */
function daySlots(entries) {
	const sorted = entries
		.map(tv => ({ ...tv, start: Number(tv.hour) * 60 + Number(tv.minute) }))
		.sort((a, b) => a.start - b.start);

	return sorted.flatMap((tv, i) => {
		if (tv.tag === TAG_NULL) return [];
		const end = i + 1 < sorted.length ? sorted[i + 1].start : 24 * 60;
		if (end <= tv.start) return [];
		return [{ start: tv.start, end, value: formatScheduleValue(tv) }];
	});
}

function dayColumn(slots, colorOf) {
	const column = el("div", { className: "day" });
	for (const { start, end, value } of slots) {
		const label = `${hhmm(start)}–${hhmm(end)}`;
		const slot = el("div", { className: `slot v${colorOf(value)}`, title: `${label} : ${value}` },
			el("strong", {}, value), el("span", {}, label));
		slot.style.top = `${start / 14.4}%`;
		slot.style.height = `${(end - start) / 14.4}%`;
		column.append(slot);
	}
	return column;
}

/* Zoom vertical : hauteur d'une journée = BASE_DAY_HEIGHT × niveau.
 * Le niveau initial est choisi pour que la plus courte plage reste lisible. */
const BASE_DAY_HEIGHT = 480;   // px, comme --day-height dans index.html
const ZOOM_LEVELS = [1, 2, 4, 8];
const MIN_SLOT_PX = 28;

function renderCalendar(schedule) {
	/* même valeur -> même couleur sur toute la semaine */
	const colors = new Map();
	const colorOf = v => {
		if (!colors.has(v)) colors.set(v, colors.size % SLOT_COLORS);
		return colors.get(v);
	};

	const days = DAYS.map((_, i) => daySlots(schedule.tv?.[i] ?? []));
	const all = days.flat();
	const shortest = Math.min(...all.map(s => s.end - s.start));
	const firstStart = Math.min(...all.map(s => s.start));

	/* une étiquette par heure ; seules celles des multiples de 3 h restent à 1× */
	const hours = el("div", { className: "hours" },
		...Array.from({ length: 25 }, (_, h) => {
			const label = el("span", { className: h % 3 ? "minor" : "" }, `${h} h`);
			label.style.top = `${h / 24 * 100}%`;
			return label;
		}));

	const calendar = el("div", { className: "calendar" },
		el("div", {}),
		...DAYS.map(d => el("div", { className: "day-name" }, d)),
		hours,
		...days.map(slots => dayColumn(slots, colorOf)));
	const scroller = el("div", { className: "calendar-scroll" }, calendar);

	const zoomOut = el("button", { type: "button", title: "Dézoomer" }, "−");
	const zoomIn = el("button", { type: "button", title: "Zoomer" }, "+");
	const level = el("span", { className: "zoom-level" });
	let zoom = 0;

	const dayHeight = () => BASE_DAY_HEIGHT * ZOOM_LEVELS[zoom];
	const viewHeight = () => scroller.clientHeight - (calendar.querySelector(".day-name")?.offsetHeight ?? 0);

	function setZoom(index, minute) {
		zoom = Math.max(0, Math.min(ZOOM_LEVELS.length - 1, index));
		const z = ZOOM_LEVELS[zoom];
		calendar.style.setProperty("--day-height", `${dayHeight()}px`);
		calendar.classList.toggle("detailed", z > 1);
		level.textContent = `${z}×`;
		zoomOut.disabled = zoom === 0;
		zoomIn.disabled = zoom === ZOOM_LEVELS.length - 1;
		if (minute !== undefined) scroller.scrollTop = minute / 1440 * dayHeight();
	}

	/* garde l'heure au centre de la vue au même endroit en changeant de zoom */
	function step(delta) {
		const half = viewHeight() / 2;
		const center = (scroller.scrollTop + half) / dayHeight() * 1440;
		setZoom(zoom + delta);
		scroller.scrollTop = center / 1440 * dayHeight() - half;
	}

	zoomOut.addEventListener("click", () => step(-1));
	zoomIn.addEventListener("click", () => step(1));
	scroller.addEventListener("wheel", e => {
		if (!e.ctrlKey) return;
		e.preventDefault();
		step(e.deltaY < 0 ? 1 : -1);
	}, { passive: false });

	const initial = ZOOM_LEVELS.findIndex(z => shortest * BASE_DAY_HEIGHT / 1440 * z >= MIN_SLOT_PX);
	setZoom(initial < 0 ? ZOOM_LEVELS.length - 1 : initial);
	/* une fois dans la page : on se place juste avant la première plage */
	if (Number.isFinite(firstStart))
		requestAnimationFrame(() => setZoom(zoom, Math.max(0, firstStart - 30)));

	return el("div", {},
		el("div", { className: "calendar-tools" },
			el("span", {}, "Zoom"), zoomOut, level, zoomIn,
			el("span", { className: "hint" }, "Ctrl + molette")),
		scroller);
}

async function openSchedule(group, deviceId, instance, chip) {
	closeEditor(group);
	const content = el("div", { className: "status" }, "Chargement du planning…");
	const close = el("button", { type: "button" }, "Fermer");
	const title = el("span", { className: "target" }, `schedule ${instance}`);
	const view = el("div", { className: "schedule-view" },
		el("div", { className: "schedule-head" }, title, close),
		content);
	close.addEventListener("click", () => view.remove());
	group.append(view);

	try {
		const params = new URLSearchParams({ device_id: deviceId, object_instance: instance });
		const schedule = await (await api(`/bacnet/network/object/schedule?${params}`)).json();
		if (schedule.name) {
			scheduleNames.set(`${deviceId}/${instance}`, schedule.name);
			title.textContent = `schedule ${instance} · ${schedule.name}`;
			chip.textContent = `${instance} · ${schedule.name}`;
			chip.title = schedule.name;
		}
		const parts = [];
		if (schedule.truncated === "true" || schedule.truncated === true)
			parts.push(el("div", { className: "status error" }, "Plus de 8 plages par jour : planning tronqué."));
		if (!(schedule.tv ?? []).some(day => day.length))
			parts.push(el("div", { className: "status" }, "Aucune plage horaire définie."));
		parts.push(renderCalendar(schedule));
		content.replaceWith(...parts);
	} catch (e) {
		console.error(e.message);
		content.className = "status error";
		content.textContent = e.message.endsWith("404")
			? "Planning indisponible (pas encore lu sur l'appareil)."
			: "Échec du chargement du planning.";
	}
}

/* ---------- Objets d'un device ---------- */
function renderObjects(body, objects, deviceId) {
	body.replaceChildren();
	if (!objects.length) {
		body.append(el("div", { className: "status" }, "Aucun objet lu pour le moment."));
		return;
	}
	/* regroupe par type : { "analog-input": [0, 1, 2], ... } */
	const groups = {};
	objects.forEach(o => (groups[o.object_type] ??= []).push(o.object_instance));

	Object.keys(groups).sort().forEach(type => {
		const group = el("div", { className: "group" });
		const chips = el("div", { className: "chips" },
			...groups[type].sort((a, b) => a - b).map(n => type === "schedule"
				? scheduleChip(deviceId, n, group)
				: objectChip(deviceId, type, n, group)));
		group.append(
			el("div", { className: "type" }, type, el("small", {}, `(${groups[type].length})`)),
			chips);
		body.append(group);
	});
}

/* Le serveur lit les objets en tâche de fond : on interroge jusqu'à avoir une liste */
async function loadObjects(deviceId, body) {
	body.replaceChildren(el("div", { className: "status" }, "Lecture des objets…"));
	try { await api("/bacnet/network/objects/read", { method: "POST", body: JSON.stringify({ device_id: deviceId }) }); }
	catch (e) { console.error(e.message); }

	for (let attempt = 0; attempt < 10; attempt++) {
		await new Promise(r => setTimeout(r, 1000));
		try {
			const objects = await (await api(`/bacnet/network/objects?device_id=${deviceId}`)).json();
			if (objects.length) {
				objectsCache.set(deviceId, objects);
				renderObjects(body, objects, deviceId);
				return;
			}
		} catch (e) { console.error(e.message); }
	}
	body.replaceChildren(el("div", { className: "status" }, "Pas de réponse de l'appareil."));
}

/* ---------- Liste des devices ---------- */
function renderDevices() {
	const container = document.getElementById("bacnet");
	const filter = document.getElementById("filter").value.trim();
	const list = devicesCache.filter(d => String(d.device_id).includes(filter));

	if (!list.length) {
		container.replaceChildren(el("div", { className: "empty" },
			devicesCache.length ? "Aucun appareil ne correspond au filtre." : "Aucun appareil. Lancez un Who-Is."));
		return;
	}

	container.replaceChildren(...list.map(d => {
		const body = el("div", { className: "body" });
		const details = el("details", { className: "device" },
			el("summary", {},
				el("span", { className: "id" }, `Device ${d.device_id}`),
				el("span", { className: "meta" }, el("span", { id : `online${d.online}` }, `online`), ` · réseau ${d.network} · APDU ${d.max_apdu}`)),
			body);

		if (openDevices.has(d.device_id)) {          // restaure l'état après un refresh
			details.open = true;
			if (objectsCache.has(d.device_id) && d.online){
				renderObjects(body, objectsCache.get(d.device_id), d.device_id);
			}
			else{
				body.append(el("div", { className: "status" }, "Device offline..."));
			}	
		}
		details.addEventListener("toggle", () => {
			if (details.open) {
				openDevices.add(d.device_id);
				if(d.online) loadObjects(d.device_id, body);
			} 
			else {
				openDevices.delete(d.device_id);
			}
		});
		return details;
	}));
}

async function fetchBacnetDevices() {
	try {
		devicesCache = await (await api("/bacnet/network/devices")).json();
		/* Pas de re-rendu pendant une saisie ou un planning ouvert : il les effacerait */
		if (!document.querySelector(".editor, .schedule-view")) renderDevices();
	} catch (e) { console.error(e.message); }
}

/* ---------- Commandes ---------- */
async function postLed(state) {
	try {
		await api("/led", { method: "POST", body: JSON.stringify({ led_num: 0, led_state: state }) });
	} catch (e) { console.error(e.message); }
}

async function postWhois() {
	try {
		await api("/bacnet/whois", { method: "POST" });
		setTimeout(fetchBacnetDevices, 6000);   // laisse le temps aux I-Am d'arriver
	} catch (e) { console.error(e.message); }
}

window.addEventListener("DOMContentLoaded", () => {
	document.getElementById("led_on").addEventListener("click", () => postLed(true));
	document.getElementById("led_off").addEventListener("click", () => postLed(false));
	document.getElementById("refresh_bacnet").addEventListener("click", fetchBacnetDevices);
	document.getElementById("send_whois").addEventListener("click", postWhois);
	document.getElementById("filter").addEventListener("input", renderDevices);

	fetchUptime();
	fetchBacnetDevices();
	setInterval(fetchUptime, 1000);
	setInterval(fetchBacnetDevices, 30 * 1000);
});
