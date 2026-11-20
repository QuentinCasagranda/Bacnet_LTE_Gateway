/*
 * Copyright (c) 2024, Witekio
 *
 * SPDX-License-Identifier: Apache-2.0
 */
async function fetchUptime()
{
	try {
		const response = await fetch("/uptime");
		if (!response.ok) {
			throw new Error(`Response status: ${response.status}`);
		}

		const json = await response.json();
		const uptime = document.getElementById("uptime");
		uptime.innerHTML = "Uptime: " + json + " milliseconds"
	} catch (error) {
		console.error(error.message);
	}
}

async function fetchBacnetObjects()
{
	try {
		const response = await fetch("/bacnet");
		if (!response.ok) {
			throw new Error(`Response status: ${response.status}`);
		}

		const json = await response.json();
		const bacnet_table = document.getElementById("bacnet");
		bacnet_table.innerHTML = `<tr>
                <th>device ID</th>
                <th>max APDU</th>
                <th>network</th>
            </tr>`
		json.forEach(element => {
			const device_id = element.device_id;
			const max_apdu = element.max_apdu;
			const network = element.network;
			let html = `<tr>
            				<td>${device_id}</td>
            				<td>${max_apdu}</td>
            				<td>${network}</td>
        				</tr>`;
			bacnet_table.insertAdjacentHTML("beforeend", html);
		});
	} catch (error) {
		console.error(error.message);
	}
}

async function postLed(state)
{
	try {
		const payload = JSON.stringify({"led_num" : 0, "led_state" : state});

		const response = await fetch("/led", {method : "POST", body : payload});
		if (!response.ok) {
			throw new Error(`Response status: ${response.status}`);
		}
	} catch (error) {
		console.error(error.message);
	}
}

window.addEventListener("DOMContentLoaded", (ev) => {
	/* Fetch the uptime once per second */
	setInterval(fetchUptime, 1000);
	setInterval(fetchBacnetObjects, 10000);


	/* POST to the LED endpoint when the buttons are pressed */
	const led_on_btn = document.getElementById("led_on");
	led_on_btn.addEventListener("click", (event) => {
		console.log("led_on clicked");
		postLed(true);
	})

	const led_off_btn = document.getElementById("led_off");
	led_off_btn.addEventListener("click", (event) => {
		console.log("led_off clicked");
		postLed(false);
	})

})
