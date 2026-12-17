
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <inttypes.h>

#include <zephyr/kernel.h>
#include <zephyr/net/tls_credentials.h>
#include <zephyr/net/http/server.h>
#include <zephyr/net/http/service.h>
#include <zephyr/net/net_ip.h>
#include <zephyr/net/socket.h>
#include <zephyr/device.h>
#include <zephyr/sys/util.h>
#include <zephyr/drivers/led.h>
#include <zephyr/data/json.h>
#include <zephyr/sys/util_macro.h>
#include <zephyr/net/net_config.h>

#include "bacnet/bactext.h"

#include "network/http_server.h"
#include "network/wifi.h"
#include "bacnet/bacnet_discovery.h"
#include "bacnet/bacnet_client.h"
#include "main.h"

#include <zephyr/logging/log.h>
LOG_MODULE_REGISTER(http_server, CONFIG_NET_HTTP_SERVER_LOG_LEVEL);

char *json_buf = NULL;   
size_t json_buf_size = 0;


/* {"device_id":1234,"object_type":"analog-value","object_instance":3,"value":"21.5","priority":8}
 * "value" is a string: it is converted according to the object's value type.
 * "priority" is optional (default WRITE_PV_DEFAULT_PRIORITY). */
struct write_pv_command {
    int32_t device_id;
    char *object_type;
    int32_t object_instance;
    char *value;
    int32_t priority;
};

static const struct json_obj_descr write_pv_command_descr[] = {
    JSON_OBJ_DESCR_PRIM(struct write_pv_command, device_id, JSON_TOK_NUMBER),
    JSON_OBJ_DESCR_PRIM(struct write_pv_command, object_type, JSON_TOK_STRING),
    JSON_OBJ_DESCR_PRIM(struct write_pv_command, object_instance, JSON_TOK_NUMBER),
    JSON_OBJ_DESCR_PRIM(struct write_pv_command, value, JSON_TOK_STRING),
    JSON_OBJ_DESCR_PRIM(struct write_pv_command, priority, JSON_TOK_NUMBER),
};

/* Index of "priority" in write_pv_command_descr: this field is optional */
#define WRITE_PV_PRIORITY_FIELD 4
#define WRITE_PV_REQUIRED_FIELDS (BIT_MASK(ARRAY_SIZE(write_pv_command_descr)) & \
                                  ~BIT(WRITE_PV_PRIORITY_FIELD))

struct read_objects_command {
    int32_t device_id;
};

static const struct json_obj_descr read_objects_command_descr[] = {
    JSON_OBJ_DESCR_PRIM(struct read_objects_command, device_id, JSON_TOK_NUMBER),
};

struct led_command {
	int led_num;
	bool led_state;
};

static const struct json_obj_descr led_command_descr[] = {
	JSON_OBJ_DESCR_PRIM(struct led_command, led_num, JSON_TOK_NUMBER),
	JSON_OBJ_DESCR_PRIM(struct led_command, led_state, JSON_TOK_TRUE),
};

static const struct device *leds_dev = DEVICE_DT_GET_ANY(gpio_leds);

static const uint8_t index_html_gz[] = {
#include "index.html.gz.inc"
};

static const uint8_t main_js_gz[] = {
#include "main.js.gz.inc"
} ;

static struct http_resource_detail_static index_html_gz_resource_detail = {
	.common = {
			.type = HTTP_RESOURCE_TYPE_STATIC,
			.bitmask_of_supported_http_methods = BIT(HTTP_GET),
			.content_encoding = "gzip",
			.content_type = "text/html",
		},
	.static_data = index_html_gz,
	.static_data_len = sizeof(index_html_gz),
};

static struct http_resource_detail_static main_js_gz_resource_detail = {
	.common = {
			.type = HTTP_RESOURCE_TYPE_STATIC,
			.bitmask_of_supported_http_methods = BIT(HTTP_GET),
			.content_encoding = "gzip",
			.content_type = "text/javascript",
		},
	.static_data = main_js_gz,
	.static_data_len = sizeof(main_js_gz),
};

static bool get_query_param(const char *url, const char *name,
                            char *out, size_t out_len)
{
    const char *q = strchr(url, '?');
    if (q == NULL || out_len == 0) {
        return false;
    }
    q++; /* skip the '?' */

    size_t name_len = strlen(name);

    while (*q != '\0') {
        // Check that the name is exactly the same
        if (strncmp(q, name, name_len) == 0 && q[name_len] == '=') {
            const char *val = q + name_len + 1;
            size_t len = strcspn(val, "&");   // The value stop at the '&' 
            if (len >= out_len) {
                len = out_len - 1;
            }
            memcpy(out, val, len);
            out[len] = '\0';
            return true;
        }
        // Check the other parameters of the url 
        q = strchr(q, '&');
        if (q == NULL) {
            break;
        }
        q++;
    }
    return false;
}


static int uptime_handler(struct http_client_ctx *client, enum http_transaction_status status,
			  const struct http_request_ctx *request_ctx,
			  struct http_response_ctx *response_ctx, void *user_data)
{
	int ret;
	static uint8_t uptime_buf[sizeof(STRINGIFY(INT64_MAX))];

	LOG_DBG("Uptime handler status %d", status);

	/* A payload is not expected with the GET request. Ignore any data and wait until
	 * final callback before sending response
	 */
	if (status == HTTP_SERVER_REQUEST_DATA_FINAL) {
		ret = snprintf(uptime_buf, sizeof(uptime_buf), "%" PRId64, k_uptime_get());
		if (ret < 0) {
			LOG_ERR("Failed to snprintf uptime, err %d", ret);
			return ret;
		}

		response_ctx->body = uptime_buf;
		response_ctx->body_len = ret;
		response_ctx->final_chunk = true;
	}

	return 0;
}

static struct http_resource_detail_dynamic uptime_resource_detail = {
	.common = {
			.type = HTTP_RESOURCE_TYPE_DYNAMIC,
			.bitmask_of_supported_http_methods = BIT(HTTP_GET),
		},
	.cb = uptime_handler,
	.user_data = NULL,
};

static void parse_led_post(uint8_t *buf, size_t len)
{
	int ret;
	struct led_command cmd;
	const int expected_return_code = BIT_MASK(ARRAY_SIZE(led_command_descr));

	ret = json_obj_parse(buf, len, led_command_descr, ARRAY_SIZE(led_command_descr), &cmd);
	if (ret != expected_return_code) {
		LOG_WRN("Failed to fully parse JSON payload, ret=%d", ret);
		return;
	}

	LOG_INF("POST request setting LED %d to state %d", cmd.led_num, cmd.led_state);

	if (leds_dev != NULL) {
		if (cmd.led_state) {
			led_on(leds_dev, cmd.led_num);
		} else {
			led_off(leds_dev, cmd.led_num);
		}
	}
}

static int led_handler(struct http_client_ctx *client, enum http_transaction_status status,
		       const struct http_request_ctx *request_ctx,
		       struct http_response_ctx *response_ctx, void *user_data)
{
	static uint8_t post_payload_buf[32];
	static size_t cursor;

	LOG_DBG("LED handler status %d, size %zu", status, request_ctx->data_len);

	if (status == HTTP_SERVER_TRANSACTION_ABORTED ||
	    status == HTTP_SERVER_TRANSACTION_COMPLETE) {
		cursor = 0;
		return 0;
	}

	if (request_ctx->data_len + cursor > sizeof(post_payload_buf)) {
		cursor = 0;
		return -ENOMEM;
	}

	/* Copy payload to our buffer. Note that even for a small payload, it may arrive split into
	 * chunks (e.g. if the header size was such that the whole HTTP request exceeds the size of
	 * the client buffer).
	 */
	memcpy(post_payload_buf + cursor, request_ctx->data, request_ctx->data_len);
	cursor += request_ctx->data_len;

	if (status == HTTP_SERVER_REQUEST_DATA_FINAL) {
		parse_led_post(post_payload_buf, cursor);
		cursor = 0;
	}

	return 0;
}

static struct http_resource_detail_dynamic led_resource_detail = {
	.common = {
			.type = HTTP_RESOURCE_TYPE_DYNAMIC,
			.bitmask_of_supported_http_methods = BIT(HTTP_POST),
		},
	.cb = led_handler,
	.user_data = NULL,
};

static int bacnet_get_network_devices_handler(struct http_client_ctx *client,
                          enum http_transaction_status status,
                          const struct http_request_ctx *request_ctx,
                          struct http_response_ctx *response_ctx,
                          void *user_data)
{
    BAC_DEV *devices = NULL;
    unsigned count;
    size_t json_size;
    size_t offset;

    ARG_UNUSED(client);
    ARG_UNUSED(request_ctx);
    ARG_UNUSED(user_data);

    LOG_DBG("bacnet handler status %d", status);

    if (status != HTTP_SERVER_REQUEST_DATA_FINAL) {
        return 0;
    }

    count = get_devices_count();

    devices = k_calloc(count, sizeof(BAC_DEV));
    if (devices == NULL) {
        LOG_ERR("Failed to allocate devices array");
        return -ENOMEM;
    }

    for (uint8_t i = 0; i < count; i++) {
		if(!device_copy_from_index(i, &devices[i])){
        	LOG_ERR("Failed to copy devices array");
		}	
    }

    /* '[' + ']' + '\0' */
    json_size = 3;

	// Dynamically calculate the buffer size
    for (uint8_t i = 0; i < count; i++) {
        json_size += snprintf(
            NULL,
            0,
            "%s{\"device_id\":%" PRIu32 ",\"max_apdu\":%u,\"network\":%u,\"online\":%s}",
            (i == 0) ? "" : ",",
            devices[i].device_id,
            devices[i].max_apdu,
            devices[i].bac_addr.net,
            (devices[i].online?"true":"false"));
    }

	if (json_size != json_buf_size) {
		if (json_buf == NULL)
		{
			json_buf = k_malloc(json_size);
			if (json_buf == NULL) {
				LOG_ERR("Failed to allocate JSON buffer");
				k_free(devices);
				return -ENOMEM;
			}else
			{
				json_buf_size = json_size;
			}
		}else
		{
			char *new_buf = k_realloc(json_buf, json_size);

			if (new_buf == NULL) {
				LOG_ERR("Failed to resize JSON buffer");
				k_free(devices);
				return -ENOMEM;
			}

			json_buf = new_buf;
			json_buf_size = json_size;
		}
		
	}
	
    offset = 0;

    offset += snprintf(json_buf + offset,
                       json_size - offset,
                       "[");

	//	write the devices infos in the buffer
    for (uint8_t i = 0; i < count; i++) {
        offset += snprintf(
            json_buf + offset,
            json_size - offset,
            "%s{\"device_id\":%" PRIu32 ",\"max_apdu\":%u,\"network\":%u,\"online\":%s}",
            (i == 0) ? "" : ",",
            devices[i].device_id,
            devices[i].max_apdu,
            devices[i].bac_addr.net,
            (devices[i].online?"true":"false"));
    }

    offset += snprintf(json_buf + offset,
                       json_size - offset,
                       "]");

    response_ctx->body = json_buf;
    response_ctx->body_len = offset;
    response_ctx->final_chunk = true;

    k_free(devices);

    return 0;
}

static struct http_resource_detail_dynamic bacnet_get_network_devices_resource_detail = {
	.common = {
			.type = HTTP_RESOURCE_TYPE_DYNAMIC,
			.bitmask_of_supported_http_methods = BIT(HTTP_GET),
		},
	.cb = bacnet_get_network_devices_handler,
	.user_data = NULL,
};

static int bacnet_get_objects_handler(struct http_client_ctx *client,
										enum http_transaction_status status,
										const struct http_request_ctx *request_ctx,
										struct http_response_ctx *response_ctx,
										void *user_data)
{

    BAC_DEV *device = NULL;
    BASIC_BAC_OBJ obj;
    BAC_SCHEDULE schedule;
    uint32_t object_count = 0;
    uint32_t schedule_count = 0;
    size_t json_size = 0;
    size_t offset = 0;

	ARG_UNUSED(request_ctx);
    ARG_UNUSED(user_data);

    if (status != HTTP_SERVER_REQUEST_DATA_FINAL) {
        return 0;
    }

    LOG_INF("url: %s", client->url_buffer);   /* pour voir ce que ta version fournit */
    char param_buff[32];
    
    if (!get_query_param(client->url_buffer, "device_id", param_buff, 32)) {
        return -EINVAL;
    }
    uint32_t id = strtoul(param_buff, NULL , 10);


	int rc = get_device_from_device_id(id, &device);
    if (rc < 0)
    {
    	LOG_ERR("Failed to get device : %i", rc);
        response_ctx->status = HTTP_404_NOT_FOUND;
        response_ctx->final_chunk = true;
        return 0;
	}
    
    object_count = MIN(get_object_count(device), MAX_OBJECTS);
    schedule_count = MIN(get_schedule_count(device), MAX_SCHEDULES);
    LOG_INF("object_count: %u, schedule_count: %u", object_count, schedule_count);


    // '[' + ']' + '\0'
    json_size = 3;

    // Dynamically calculate the buffer size
    for (uint32_t i = 0; i < object_count; i++) {
        copy_object_of_dev_by_index(device, i, &obj);
        json_size += snprintf(
            NULL,
            0,
            "%s{\"object_type\":\"%s\",\"object_instance\":%u}",
            (i == 0) ? "" : ",",
            bactext_object_type_name(obj.info.type),
            obj.info.instance);
    }

    /* Schedules are stored in a separate table: append them to the list */
    for (uint32_t i = 0; i < schedule_count; i++) {
        copy_schedule_of_dev_by_index(device, i, &schedule);
        json_size += snprintf(
            NULL,
            0,
            "%s{\"object_type\":\"schedule\",\"object_instance\":%u}",
            (object_count + i == 0) ? "" : ",",
            schedule.instance);
    }

    if (json_size != json_buf_size) {
        if (json_buf == NULL)
        {
            json_buf = k_malloc(json_size);
            if (json_buf == NULL) {
                LOG_ERR("Failed to allocate JSON buffer");
                return -ENOMEM;
            }else
            {
                json_buf_size = json_size;
            }
        }else
        {
            char *new_buf = k_realloc(json_buf, json_size);

            if (new_buf == NULL) {
                LOG_ERR("Failed to resize JSON buffer");
                return -ENOMEM;
            }

            json_buf = new_buf;
            json_buf_size = json_size;
        }
        
    }
    
    
    offset = 0;

    offset += snprintf(json_buf + offset,
                    json_size - offset,
                    "[");

    //	write the devices infos in the buffer
    for (uint32_t i = 0; i < object_count; i++) {
        copy_object_of_dev_by_index(device, i, &obj);
        offset += snprintf(
            json_buf + offset,
            json_size - offset,
            "%s{\"object_type\":\"%s\",\"object_instance\":%u}",
            (i == 0) ? "" : ",",
            bactext_object_type_name(obj.info.type),
            obj.info.instance);
    }

    for (uint32_t i = 0; i < schedule_count; i++) {
        copy_schedule_of_dev_by_index(device, i, &schedule);
        offset += snprintf(
            json_buf + offset,
            json_size - offset,
            "%s{\"object_type\":\"schedule\",\"object_instance\":%u}",
            (object_count + i == 0) ? "" : ",",
            schedule.instance);
    }

    offset += snprintf(json_buf + offset,
                    json_size - offset,
                    "]");
    
    response_ctx->body = json_buf;
    response_ctx->body_len = offset;
    response_ctx->final_chunk = true;


    return 0;
}

static struct http_resource_detail_dynamic bacnet_get_objects_resource_detail = {
	.common = {
			.type = HTTP_RESOURCE_TYPE_DYNAMIC,
			.bitmask_of_supported_http_methods = BIT(HTTP_GET),
		},
	.cb = bacnet_get_objects_handler,
	.user_data = NULL,
};

static int bacnet_get_object_property_handler(struct http_client_ctx *client,
										enum http_transaction_status status,
										const struct http_request_ctx *request_ctx,
										struct http_response_ctx *response_ctx,
										void *user_data)
{

    BAC_DEV *device = NULL;
    BASIC_BAC_OBJ obj;
    size_t json_size = 0;
    size_t offset = 0;

	ARG_UNUSED(request_ctx);
    ARG_UNUSED(user_data);

    if (status != HTTP_SERVER_REQUEST_DATA_FINAL) {
        return 0;
    }

    LOG_INF("url: %s", client->url_buffer);  
    char param_buff[32];
    
    if (!get_query_param(client->url_buffer, "device_id", param_buff, 32)) {
        return -EINVAL;
    }
    uint32_t id = strtoul(param_buff, NULL , 10);

    if (!get_query_param(client->url_buffer, "object_type", param_buff, 32)) {
        return -EINVAL;
    }
    uint32_t type;
    if (!bactext_object_type_index(param_buff, &type)){
        return -EINVAL;
    }

    if (!get_query_param(client->url_buffer, "object_instance", param_buff, 32)) {
        return -EINVAL;
    }
    uint32_t instance = strtoul(param_buff, NULL , 10);

	int rc = get_device_from_device_id(id, &device);
    if (rc < 0 || device == NULL)
    {
    	LOG_ERR("Failed to get device : %i", rc);
        response_ctx->status = HTTP_404_NOT_FOUND;
        response_ctx->final_chunk = true;
        return 0;
	}

    const BACNET_OBJECT_ID obj_id = {
        .type = type,
        .instance = instance
    };

    if (!copy_object_of_dev(device, obj_id, &obj))
    {
        response_ctx->status = HTTP_404_NOT_FOUND;
        response_ctx->final_chunk = true;
        return 0;
    }

    {
        /* '\0' */
        json_size = 1;
        if(obj.value_tag == BACNET_APPLICATION_TAG_REAL){

            json_size += snprintf(
                NULL,
                0,
                "{\"name\":\"%s\",\"value\":%f}",
                obj.name,
                (double)obj.value.real);
        }else{
           json_size += snprintf(
                NULL,
                0,
                "{\"name\":\"%s\",\"value\":%u}",
                obj.name,
                obj.value.uint);
        }


        if (json_size != json_buf_size) {
            if (json_buf == NULL)
            {
                json_buf = k_malloc(json_size);
                if (json_buf == NULL) {
                    LOG_ERR("Failed to allocate JSON buffer");
                    return -ENOMEM;
                }else
                {
                    json_buf_size = json_size;
                }
            }else
            {
                char *new_buf = k_realloc(json_buf, json_size);

                if (new_buf == NULL) {
                    LOG_ERR("Failed to resize JSON buffer");
                    return -ENOMEM;
                }

                json_buf = new_buf;
                json_buf_size = json_size;
            }
            
        }
        
        
        if(obj.value_tag == BACNET_APPLICATION_TAG_REAL){
            offset = snprintf(
                json_buf,
                json_size,
                "{\"name\":\"%s\",\"value\":%f}",
                obj.name,
                (double)obj.value.real);
        }else{
            offset = snprintf(
                json_buf,
                json_size,
                "{\"name\":\"%s\",\"value\":%u}",
                obj.name,
                obj.value.uint);
        }
    }
    response_ctx->body = json_buf;
    response_ctx->body_len = offset;
    response_ctx->final_chunk = true;


    return 0;
}

static struct http_resource_detail_dynamic bacnet_get_object_property_resource_detail = {
	.common = {
			.type = HTTP_RESOURCE_TYPE_DYNAMIC,
			.bitmask_of_supported_http_methods = BIT(HTTP_GET),
		},
	.cb = bacnet_get_object_property_handler,
	.user_data = NULL,
};

static int bacnet_get_schedule_property_handler(struct http_client_ctx *client,
										enum http_transaction_status status,
										const struct http_request_ctx *request_ctx,
										struct http_response_ctx *response_ctx,
										void *user_data)
{

    BAC_DEV *device = NULL;
    BAC_SCHEDULE schedule;
    size_t json_size = 0;
    size_t offset = 0;

	ARG_UNUSED(request_ctx);
    ARG_UNUSED(user_data);

    if (status != HTTP_SERVER_REQUEST_DATA_FINAL) {
        return 0;
    }

    LOG_INF("url: %s", client->url_buffer);  
    char param_buff[32];
    
    if (!get_query_param(client->url_buffer, "device_id", param_buff, 32)) {
        return -EINVAL;
    }
    uint32_t id = strtoul(param_buff, NULL , 10);

    if (!get_query_param(client->url_buffer, "object_instance", param_buff, 32)) {
        return -EINVAL;
    }
    uint32_t instance = strtoul(param_buff, NULL , 10);

	int rc = get_device_from_device_id(id, &device);
    if (rc < 0 || device == NULL)
    {
    	LOG_ERR("Failed to get device : %i", rc);
        response_ctx->status = HTTP_404_NOT_FOUND;
        response_ctx->final_chunk = true;
        return 0;
	}

    if (!copy_schedule_of_dev(device, instance, &schedule))
    {
        response_ctx->status = HTTP_404_NOT_FOUND;
        response_ctx->final_chunk = true;
        return 0;
    }

    {
        /* '\0' */
        json_size = 1;

        json_size += snprintf(
            NULL,
            0,
            "{\"name\":\"%s\",\"truncated\":\"%s\",\"tv_count\":[%u,%u,%u,%u,%u,%u,%u],\"tv\":[",
            schedule.name,
            (schedule.truncated)?"true":"false",
            schedule.tv_count[0],schedule.tv_count[1],schedule.tv_count[2],
            schedule.tv_count[3],schedule.tv_count[4],schedule.tv_count[5],schedule.tv_count[6]);

        for (size_t i = 0; i < 7; i++)
        {
            /* '[' or ',' + '['*/
            json_size += (i==0)? 1 : 2;
            for (size_t j = 0; j < schedule.tv_count[i]; j++)
            {
                switch (schedule.tv[i][j].tag)
                {
                case BACNET_APPLICATION_TAG_REAL:
                    json_size += snprintf(
                        NULL,
                        0,
                        "%s{\"hour\":\"%u\",\"minute\":\"%u\",\"tag\":%u,\"value\":%f}",
                        (j == 0) ? "" : ",",
                        schedule.tv[i][j].hour,
                        schedule.tv[i][j].minute,
                        schedule.tv[i][j].tag,
                        (double)schedule.tv[i][j].value.real);
                    break;

                case BACNET_APPLICATION_TAG_SIGNED_INT:
                    json_size += snprintf(
                        NULL,
                        0,
                        "%s{\"hour\":\"%u\",\"minute\":\"%u\",\"tag\":%u,\"value\":%i}",
                        (j == 0) ? "" : ",",
                        schedule.tv[i][j].hour,
                        schedule.tv[i][j].minute,
                        schedule.tv[i][j].tag,
                        schedule.tv[i][j].value.signed_int);
                    break;

                case BACNET_APPLICATION_TAG_BOOLEAN:
                    json_size += snprintf(
                        NULL,
                        0,
                        "%s{\"hour\":\"%u\",\"minute\":\"%u\",\"tag\":%u,\"value\":%s}",
                        (j == 0) ? "" : ",",
                        schedule.tv[i][j].hour,
                        schedule.tv[i][j].minute,
                        schedule.tv[i][j].tag,
                        (schedule.tv[i][j].value.boolean)?"true":"false");
                    break;
                
                default:
                    json_size += snprintf(
                        NULL,
                        0,
                        "%s{\"hour\":\"%u\",\"minute\":\"%u\",\"tag\":%u,\"value\":%u}",
                        (j == 0) ? "" : ",",
                        schedule.tv[i][j].hour,
                        schedule.tv[i][j].minute,
                        schedule.tv[i][j].tag,
                        schedule.tv[i][j].value.uint);
                    break;
                }            
            }
            /* ']' */
            json_size += 1;
        }

        /* ']}' */
            json_size += 2;

        if (json_size != json_buf_size) {
            if (json_buf == NULL)
            {
                json_buf = k_malloc(json_size);
                if (json_buf == NULL) {
                    LOG_ERR("Failed to allocate JSON buffer");
                    return -ENOMEM;
                }else
                {
                    json_buf_size = json_size;
                }
            }else
            {
                char *new_buf = k_realloc(json_buf, json_size);

                if (new_buf == NULL) {
                    LOG_ERR("Failed to resize JSON buffer");
                    return -ENOMEM;
                }

                json_buf = new_buf;
                json_buf_size = json_size;
            }
            
        }
        
        
        offset = 0;
        

        offset += snprintf(
            json_buf + offset,
            json_size - offset,
            "{\"name\":\"%s\",\"truncated\":\"%s\",\"tv_count\":[%u,%u,%u,%u,%u,%u,%u],\"tv\":[",
            schedule.name,
            (schedule.truncated)?"true":"false",
            schedule.tv_count[0],schedule.tv_count[1],schedule.tv_count[2],
            schedule.tv_count[3],schedule.tv_count[4],schedule.tv_count[5],schedule.tv_count[6]);

        for (size_t i = 0; i < 7; i++)
        {
        
            offset += snprintf(json_buf + offset,
                    json_size - offset,
                    "%s", (i==0)? "[" : ",[");


            for (size_t j = 0; j < schedule.tv_count[i]; j++)
            {
                switch (schedule.tv[i][j].tag)
                {
                case BACNET_APPLICATION_TAG_REAL:
                    offset += snprintf(
                        json_buf + offset,
                        json_size - offset,
                        "%s{\"hour\":\"%u\",\"minute\":\"%u\",\"tag\":%u,\"value\":%f}",
                        (j == 0) ? "" : ",",
                        schedule.tv[i][j].hour,
                        schedule.tv[i][j].minute,
                        schedule.tv[i][j].tag,
                        (double)schedule.tv[i][j].value.real);
                    break;

                case BACNET_APPLICATION_TAG_SIGNED_INT:
                    offset += snprintf(
                        json_buf + offset,
                        json_size - offset,
                        "%s{\"hour\":\"%u\",\"minute\":\"%u\",\"tag\":%u,\"value\":%i}",
                        (j == 0) ? "" : ",",
                        schedule.tv[i][j].hour,
                        schedule.tv[i][j].minute,
                        schedule.tv[i][j].tag,
                        schedule.tv[i][j].value.signed_int);
                    break;

                case BACNET_APPLICATION_TAG_BOOLEAN:
                    offset += snprintf(
                        json_buf + offset,
                        json_size - offset,
                        "%s{\"hour\":\"%u\",\"minute\":\"%u\",\"tag\":%u,\"value\":%s}",
                        (j == 0) ? "" : ",",
                        schedule.tv[i][j].hour,
                        schedule.tv[i][j].minute,
                        schedule.tv[i][j].tag,
                        (schedule.tv[i][j].value.boolean)?"true":"false");
                    break;
                
                default:
                    offset += snprintf(
                        json_buf + offset,
                        json_size - offset,
                        "%s{\"hour\":\"%u\",\"minute\":\"%u\",\"tag\":%u,\"value\":%u}",
                        (j == 0) ? "" : ",",
                        schedule.tv[i][j].hour,
                        schedule.tv[i][j].minute,
                        schedule.tv[i][j].tag,
                        schedule.tv[i][j].value.uint);
                    break;
                }            
            }

            offset += snprintf(json_buf + offset,
                    json_size - offset,
                    "]");
        }
        
        offset += snprintf(json_buf + offset,
                    json_size - offset,
                    "]}");

        

    }
    response_ctx->body = json_buf;
    response_ctx->body_len = offset;
    response_ctx->final_chunk = true;


    return 0;
}

static struct http_resource_detail_dynamic bacnet_get_schedule_property_resource_detail = {
	.common = {
			.type = HTTP_RESOURCE_TYPE_DYNAMIC,
			.bitmask_of_supported_http_methods = BIT(HTTP_GET),
		},
	.cb = bacnet_get_schedule_property_handler,
	.user_data = NULL,
};


/**
 * @brief Value tag used when the object's Present_Value has not been read yet.
 */
static uint8_t default_value_tag(BACNET_OBJECT_TYPE type)
{
    switch (type) {
    case OBJECT_ANALOG_INPUT:
    case OBJECT_ANALOG_OUTPUT:
    case OBJECT_ANALOG_VALUE:
        return BACNET_APPLICATION_TAG_REAL;
    case OBJECT_BINARY_INPUT:
    case OBJECT_BINARY_OUTPUT:
    case OBJECT_BINARY_VALUE:
        return BACNET_APPLICATION_TAG_ENUMERATED;
    case OBJECT_MULTI_STATE_INPUT:
    case OBJECT_MULTI_STATE_OUTPUT:
    case OBJECT_MULTI_STATE_VALUE:
        return BACNET_APPLICATION_TAG_UNSIGNED_INT;
    default:
        return BACNET_APPLICATION_TAG_NULL;
    }
}

/**
 * @brief Convert the text value of the JSON request according to the tag.
 *
 * @retval true The value was converted and stored in req.
 * @retval false The text is not a valid value for this tag.
 */
static bool parse_write_value(const char *text, uint8_t tag, struct write_pv_req *req)
{
    char *end;

    switch (tag) {
    case BACNET_APPLICATION_TAG_REAL:
        req->value.real = strtof(text, &end);
        return end != text && *end == '\0';

    case BACNET_APPLICATION_TAG_ENUMERATED:
        /* Binary objects: accept "active" / "inactive" */
        if (strcmp(text, "active") == 0) {
            req->value.uint = 1;
            return true;
        }
        if (strcmp(text, "inactive") == 0) {
            req->value.uint = 0;
            return true;
        }
        __fallthrough;
    case BACNET_APPLICATION_TAG_UNSIGNED_INT:
        req->value.uint = strtoul(text, &end, 10);
        return end != text && *end == '\0';

    case BACNET_APPLICATION_TAG_BOOLEAN:
        if (strcmp(text, "true") == 0 || strcmp(text, "1") == 0) {
            req->value.boolean = true;
            return true;
        }
        if (strcmp(text, "false") == 0 || strcmp(text, "0") == 0) {
            req->value.boolean = false;
            return true;
        }
        return false;

    default:
        return false;
    }
}

/**
 * @brief Build and queue a WriteProperty request from the JSON payload.
 *
 * @return HTTP status to send back.
 */
static enum http_status handle_write_pv(uint8_t *payload, size_t len)
{
    struct write_pv_command cmd = { 0 };
    struct write_pv_req req = { 0 };
    BAC_DEV *device = NULL;
    BASIC_BAC_OBJ obj;
    uint32_t type;

    int ret = json_obj_parse((char *)payload, len, write_pv_command_descr,
                             ARRAY_SIZE(write_pv_command_descr), &cmd);
    if (ret < 0 || (ret & WRITE_PV_REQUIRED_FIELDS) != WRITE_PV_REQUIRED_FIELDS) {
        LOG_WRN("Bad JSON, ret=%d", ret);
        return HTTP_400_BAD_REQUEST;
    }

    if (!bactext_object_type_index(cmd.object_type, &type)) {
        LOG_WRN("Unknown object type '%s'", cmd.object_type);
        return HTTP_400_BAD_REQUEST;
    }

    req.device_id = (uint32_t)cmd.device_id;
    req.obj_id.type = (BACNET_OBJECT_TYPE)type;
    req.obj_id.instance = (uint32_t)cmd.object_instance;

    if (ret & BIT(WRITE_PV_PRIORITY_FIELD)) {
        if (cmd.priority < 1 || cmd.priority > 16) {
            return HTTP_400_BAD_REQUEST;
        }
        req.priority = (uint8_t)cmd.priority;
    } else {
        req.priority = WRITE_PV_DEFAULT_PRIORITY;
    }

    if (get_device_from_device_id(req.device_id, &device) < 0 || device == NULL) {
        return HTTP_404_NOT_FOUND;
    }

    if (!copy_object_of_dev(device, req.obj_id, &obj)) {
        return HTTP_404_NOT_FOUND;
    }

    /* Value type: from the last read, or deduced from the object type */
    req.tag = obj.value_tag;
    if (req.tag == BACNET_APPLICATION_TAG_NULL) {
        req.tag = default_value_tag(req.obj_id.type);
    }

    if (!parse_write_value(cmd.value, req.tag, &req)) {
        LOG_WRN("Invalid value '%s' for tag %u", cmd.value, req.tag);
        return HTTP_400_BAD_REQUEST;
    }

    ret = request_write_present_value(&req);
    LOG_INF("Write request for device %u, %s %u -> %d", req.device_id,
            cmd.object_type, req.obj_id.instance, ret);

    switch (ret) {
    case 0:
        return HTTP_202_ACCEPTED;
    case -ENODEV:
        return HTTP_404_NOT_FOUND;
    default:
        return HTTP_503_SERVICE_UNAVAILABLE;
    }
}

static int post_bacnet_write_object_property_handler(struct http_client_ctx *client,
										enum http_transaction_status status,
										const struct http_request_ctx *request_ctx,
										struct http_response_ctx *response_ctx,
										void *user_data)
{
    /* +1 for the '\0': json_obj_parse writes in the buffer and the
     * char* fields of the command point into it */
    static uint8_t payload[128 + 1];
    static size_t cursor;

    ARG_UNUSED(client);
    ARG_UNUSED(user_data);

    if (status == HTTP_SERVER_TRANSACTION_ABORTED ||
        status == HTTP_SERVER_TRANSACTION_COMPLETE) {
        cursor = 0;
        return 0;
    }

    if (request_ctx->data_len + cursor > sizeof(payload) - 1) {
        cursor = 0;
        return -ENOMEM;
    }

    memcpy(payload + cursor, request_ctx->data, request_ctx->data_len);
    cursor += request_ctx->data_len;

    if (status == HTTP_SERVER_REQUEST_DATA_FINAL) {
        payload[cursor] = '\0';
        response_ctx->status = handle_write_pv(payload, cursor);
        response_ctx->final_chunk = true;
        cursor = 0;
    }
    return 0;
}

static struct http_resource_detail_dynamic bacnet_write_object_property_resource_detail = {
	.common = {
			.type = HTTP_RESOURCE_TYPE_DYNAMIC,
			.bitmask_of_supported_http_methods = BIT(HTTP_POST),
		},
	.cb = post_bacnet_write_object_property_handler,
	.user_data = NULL,
};

static int post_bacnet_read_objects_handler(struct http_client_ctx *client,
                               enum http_transaction_status status,
                               const struct http_request_ctx *request_ctx,
                               struct http_response_ctx *response_ctx,
                               void *user_data)
{
    static uint8_t payload[48];
    static size_t cursor;
    struct read_objects_command cmd;

    ARG_UNUSED(client);
    ARG_UNUSED(user_data);
    if (status == HTTP_SERVER_TRANSACTION_ABORTED ||
        status == HTTP_SERVER_TRANSACTION_COMPLETE) {
        cursor = 0;
        return 0;
    }

    if (request_ctx->data_len + cursor > sizeof(payload)) {
        cursor = 0;
        return -ENOMEM;
    }
	;
    memcpy(payload + cursor, request_ctx->data, request_ctx->data_len);
    cursor += request_ctx->data_len;

    if (status == HTTP_SERVER_REQUEST_DATA_FINAL) {
        int ret = json_obj_parse(payload, cursor, read_objects_command_descr,
                                 ARRAY_SIZE(read_objects_command_descr), &cmd);
        cursor = 0;

        if (ret != BIT_MASK(ARRAY_SIZE(read_objects_command_descr))) {
            LOG_WRN("Bad JSON, ret=%d", ret);
            return -EINVAL;
        }
        ret = request_read_objects((uint32_t)cmd.device_id);

        LOG_INF("Read request for %d -> %d", cmd.device_id, ret);
    }
    return 0;
}

static struct http_resource_detail_dynamic post_bacnet_read_objects_resource_detail = {
    .common = {
        .type = HTTP_RESOURCE_TYPE_DYNAMIC,
        .bitmask_of_supported_http_methods = BIT(HTTP_POST),
    },
    .cb = post_bacnet_read_objects_handler,
    .user_data = NULL,
};


static int bacnet_whois_handler(struct http_client_ctx *client,
                                enum http_transaction_status status,
                                const struct http_request_ctx *request_ctx,
                                struct http_response_ctx *response_ctx,
                                void *user_data)
{
    ARG_UNUSED(client);
    ARG_UNUSED(request_ctx);
    ARG_UNUSED(response_ctx);
    ARG_UNUSED(user_data);

    if (status != HTTP_SERVER_REQUEST_DATA_FINAL) {
        return 0;
    }

    int ret = request_whois();
    LOG_INF("Manual Who-Is request -> %d", ret);
    return 0;
}

static struct http_resource_detail_dynamic bacnet_whois_detail = {
    .common = {
        .type = HTTP_RESOURCE_TYPE_DYNAMIC,
        .bitmask_of_supported_http_methods = BIT(HTTP_POST),
    },
    .cb = bacnet_whois_handler,
    .user_data = NULL,
};


static uint16_t http_service_port = 80;
HTTP_SERVICE_DEFINE(http_service, NULL, &http_service_port,
		    CONFIG_HTTP_SERVER_MAX_CLIENTS, 10, NULL, NULL, NULL);

HTTP_RESOURCE_DEFINE(index_html_gz_resource, http_service, "/",
		     &index_html_gz_resource_detail);

HTTP_RESOURCE_DEFINE(main_js_gz_resource, http_service, "/main.js",
		     &main_js_gz_resource_detail);

HTTP_RESOURCE_DEFINE(uptime_resource, http_service, "/uptime", &uptime_resource_detail);

HTTP_RESOURCE_DEFINE(led_resource, http_service, "/led", &led_resource_detail);

HTTP_RESOURCE_DEFINE(bacnet_get_network_devices_resource, http_service, "/bacnet/network/devices", &bacnet_get_network_devices_resource_detail);

HTTP_RESOURCE_DEFINE(post_bacnet_read_objects_resource, http_service, "/bacnet/network/objects/read", &post_bacnet_read_objects_resource_detail);

HTTP_RESOURCE_DEFINE(bacnet_get_objects_resource, http_service, "/bacnet/network/objects", &bacnet_get_objects_resource_detail);

HTTP_RESOURCE_DEFINE(bacnet_get_object_property_resource, http_service, "/bacnet/network/object/property", &bacnet_get_object_property_resource_detail);

HTTP_RESOURCE_DEFINE(bacnet_get_schedule_property_resource, http_service, "/bacnet/network/object/schedule", &bacnet_get_schedule_property_resource_detail);

HTTP_RESOURCE_DEFINE(bacnet_whois_resource, http_service, "/bacnet/whois", &bacnet_whois_detail);

HTTP_RESOURCE_DEFINE(bacnet_write_object_property_resource, http_service, "/bacnet/network/object/write", &bacnet_write_object_property_resource_detail);



static int web_server_start(void)
{
	return http_server_start();
}

static int web_server_stop(void)
{
	return http_server_stop();
}

void http_server_task (void *p1, void *p2, void *p3){
    ARG_UNUSED(p1);
    ARG_UNUSED(p2);
    ARG_UNUSED(p3);
    bool server_status = 0, old_server_status = 0; // 1 = server running, 0 = server stopped
    int ret;
 
    while (true){
        k_sleep(K_SECONDS(1));
        //   Check network status
        if (wifi_connected)
        {
            server_status = 1;
        }else
        {
            server_status = 0;
        }
        
        // Start or Stop the http server folowing the network status
        if (server_status != old_server_status)
        {
            old_server_status = server_status;
            if(!server_status)
            {
                ret = web_server_stop();
                LOG_INF("Web server stoped, error %d", ret);
                if (ret < 0){
                    LOG_ERR("Failed to stop web server, error %d", ret);
                }
            }else
            {
                ret = web_server_start();
                LOG_INF("Web server started, error %d", ret);
                if (ret < 0){
                    LOG_ERR("Failed to start web server, error %d", ret);
                }
            }   
        }

    }
}