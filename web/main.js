/* Etat côté navigateur */
const openDevices = new Set();      // devices dépliés (conservés lors d'un refresh)
const objectsCache = new Map();     // device_id -> liste d'objets déjà reçue
let devicesCache = [];
const propertyCache = new Map();    // "device/type/instance" -> { name, value }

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
		const prop = await (await api(`/bacnet/object/property?${params}`)).json();
		propertyCache.set(key, prop);
		showProperty(chip, instance, prop);
	} catch (e) {
		console.error(e.message);
		chip.textContent = `${instance} · ?`;
	}
}

function objectChip(deviceId, type, instance) {
	const chip = el("button", { type: "button", className: "chip" }, String(instance));
	const cached = propertyCache.get(`${deviceId}/${type}/${instance}`);
	if (cached) showProperty(chip, instance, cached);
	chip.addEventListener("click", () => fetchProperty(deviceId, type, instance, chip));
	return chip;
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
		const chips = el("div", { className: "chips" },
			...groups[type].sort((a, b) => a - b).map(n => objectChip(deviceId, type, n)));
		body.append(el("div", { className: "group" },
			el("div", { className: "type" }, type, el("small", {}, `(${groups[type].length})`)),
			chips));
	});
}

/* Le serveur lit les objets en tâche de fond : on interroge jusqu'à avoir une liste */
async function loadObjects(deviceId, body) {
	body.replaceChildren(el("div", { className: "status" }, "Lecture des objets…"));
	try { await api("/bacnet/read", { method: "POST", body: JSON.stringify({ device_id: deviceId }) }); }
	catch (e) { console.error(e.message); }

	for (let attempt = 0; attempt < 10; attempt++) {
		await new Promise(r => setTimeout(r, 1000));
		try {
			const objects = await (await api(`/bacnet/objects?device_id=${deviceId}`)).json();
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
		devicesCache = await (await api("/bacnet")).json();
		renderDevices();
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
