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

async function fetchBacnetDevices()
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
                <th>objects</th>
            </tr>`
		json.forEach(element => {
			const device_id = element.device_id;
			const max_apdu = element.max_apdu;
			const network = element.network;
			let html = `<tr>
            				<td>${device_id}</td>
            				<td>${max_apdu}</td>
            				<td>${network}</td>
							<td>
								<button id="${device_id}" class="dropdown-toggle">
  								<svg class="arrow" width="12" height="8" viewBox="0 0 12 8" fill="none" xmlns="http://www.w3.org/2000/svg" aria-hidden="true">
    								<path d="M1 1.5L6 6.5L11 1.5" stroke="currentColor" stroke-width="1.5" stroke-linecap="round" stroke-linejoin="round"/>
  								</svg>
								</button>
							</td>
        				</tr>`;
			bacnet_table.insertAdjacentHTML("beforeend", html);
			const btn = document.getElementById(`${device_id}`);
			btn.addEventListener("click", (e) => {
				postDevice(device_id);
				const tablerow = e.currentTarget.closest("tr");
				fetchDeviceObject(device_id, tablerow);
			});
		});
	} catch (error) {
		console.error(error.message);
	}
}

async function fetchDeviceObject(device_id, tablerow)
{
	try {
		const response = await fetch("/bacnet/objects?device_id=" + device_id, {method : "GET"});
		if (!response.ok) {
			throw new Error(`Response status: ${response.status}`);
		}

		const json = await response.json();
		const oldtablerow = document.getElementById(device_id +"_objects");
		if (oldtablerow) {
			oldtablerow.remove();
			}
		const newtablerow = document.createElement("tr");
		newtablerow.classList = "objects-row";
		newtablerow.id = device_id +"_objects";
		const tabledata = document.createElement("td");
		tabledata.colSpan = 4;
		const tablebody = document.createElement("tbody");
		const table = document.createElement("table");
		table.classList = "objects-table";
		table.style = "width : max"
		tablebody.innerHTML = `<tr>
								<th>Object Type</th>
								<th>Object Instance</th>
            				   </tr>`;
		table.appendChild(tablebody);
		newtablerow.appendChild(tabledata);
		tabledata.appendChild(table);


		json.forEach(element => {
			const object_type = element.object_type;
			const object_instance = element.object_instance;
			let html = `<tr>
            				<td>${object_type}</td>
            				<td>${object_instance}</td>
        				</tr>`;
			tablebody.insertAdjacentHTML("beforeend",html);
			});
		tablerow.after(newtablerow);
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

async function postDevice(device_id)
{
	try {
		const payload = JSON.stringify({"device_id" : device_id });

		const response = await fetch("/bacnet/read", {method : "POST", body : payload});
		if (!response.ok) {
			throw new Error(`Response status: ${response.status}`);
		}
	} catch (error) {
		console.error(error.message);
	}
}

async function postWhois()
{
	try {
		
		const response = await fetch("/bacnet/whois", {method : "POST"});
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
	setInterval(fetchBacnetDevices, 10*60*1000);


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
	
	const refresh_btn = document.getElementById("refresh_bacnet");
	refresh_btn.addEventListener("click", (event) => {
		console.log("refresh");
		fetchBacnetDevices();
	})

	const whois_btn = document.getElementById("send_whois");
	whois_btn.addEventListener("click", (event) => {
		console.log("send whois");
		postWhois();
	})

})
