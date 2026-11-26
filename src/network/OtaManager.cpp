#include "OtaManager.h"
#include "BleManager.h"
#include "WifiManager.h"
#include "config.h"
#include "utils/Logger.h"
#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <Preferences.h>
#include <esp_ota_ops.h>
#include <esp_system.h>
#include <mbedtls/sha256.h>
#include <mbedtls/x509_crt.h>
#include <time.h>
#include <algorithm>

#if __has_include("ota_config.h")
#include "ota_config.h"
#else
#define OTA_API_BASE ""
#define OTA_ROOT_CA ""
#endif
#include "OtaTlsSnapshot.h"
#include <esp_attr.h>

// OTA progress breadcrumb in RTC memory. It survives panics, watchdog and software
// resets (not a full power loss), so after an unexpected reboot the next boot can say
// which OTA step was running. Also logged live so the serial monitor shows the step.
namespace {
enum OtaStage : uint8_t { STAGE_IDLE, STAGE_CLOCK, STAGE_MANIFEST, STAGE_BINARY_REQUEST,
                          STAGE_FLASH_BEGIN, STAGE_DOWNLOAD, STAGE_FINALIZE, STAGE_REBOOT };
const char* const STAGE_NAMES[]={"idle","clock_sync","manifest_tls","binary_request",
                                  "flash_begin","downloading","finalizing","rebooting"};
constexpr uint32_t STAGE_MAGIC=0x07A5EED1;
RTC_NOINIT_ATTR uint32_t rtcStageMagic;
RTC_NOINIT_ATTR uint32_t rtcStage; // stage | (percent << 8)
String bootReport;

void setStage(OtaStage stage,int percent=0) {
    rtcStageMagic=STAGE_MAGIC; rtcStage=stage|(uint32_t(percent)<<8);
    LOG_I("OTA","stage %s %d%% heap=%u maxBlock=%u",STAGE_NAMES[stage],percent,
          (unsigned)ESP.getFreeHeap(),(unsigned)ESP.getMaxAllocHeap());
}
const char* resetName(esp_reset_reason_t reason) {
    switch (reason) {
        case ESP_RST_POWERON: return "power_on";
        case ESP_RST_EXT: return "external_pin";
        case ESP_RST_SW: return "software";
        case ESP_RST_PANIC: return "panic";
        case ESP_RST_INT_WDT: return "interrupt_watchdog";
        case ESP_RST_TASK_WDT: return "task_watchdog";
        case ESP_RST_WDT: return "other_watchdog";
        case ESP_RST_DEEPSLEEP: return "deep_sleep";
        case ESP_RST_BROWNOUT: return "brownout";
        default: return "unknown";
    }
}
}

// DIAGNOSTIC: logs one line per certificate while mbedtls checks the snapshot chain.
static int logVerifiedCert(void*, mbedtls_x509_crt* crt, int depth, uint32_t* flags) {
    char subject[96]={}; mbedtls_x509_dn_gets(subject,sizeof(subject),&crt->subject);
    char info[192]={};
    if (*flags) {
        mbedtls_x509_crt_verify_info(info,sizeof(info),"",*flags);
        for (char* c=info; *c; ++c) if (*c=='\n') *c=' ';
    }
    LOG_E("OTA","  depth %d [%s] flags=0x%08x %s",depth,subject,(unsigned)*flags,info);
    return 0;
}

// DIAGNOSTIC: after a -9984 handshake failure, verify a stored copy of the server's
// chain against OTA_ROOT_CA with the same mbedtls, so the log shows which certificate
// fails and the exact reason (untrusted, bad signature, unsupported curve, dates...).
static void diagnoseCertificateChain() {
    String host=String(OTA_API_BASE); host.replace("https://","");
    const int end=host.indexOf('/'); if (end>=0) host=host.substring(0,end);
    const time_t now=time(nullptr); char clock[32]; strftime(clock,sizeof(clock),"%Y-%m-%dT%H:%M:%SZ",gmtime(&now));
    mbedtls_x509_crt roots, chain; mbedtls_x509_crt_init(&roots); mbedtls_x509_crt_init(&chain);
    // Positive results are the number of certificates that failed to parse.
    const int rootsParse=mbedtls_x509_crt_parse(&roots,(const unsigned char*)OTA_ROOT_CA,strlen(OTA_ROOT_CA)+1);
    const int chainParse=mbedtls_x509_crt_parse(&chain,(const unsigned char*)OTA_TLS_CHAIN_SNAPSHOT,
                                                strlen(OTA_TLS_CHAIN_SNAPSHOT)+1);
    LOG_E("OTA","TLS diag: device clock %s, host %s, roots parse=%d, chain parse=%d",
          clock,host.c_str(),rootsParse,chainParse);
    for (const mbedtls_x509_crt* c=&roots; c && c->raw.len; c=c->next) {
        char subject[96]={}; mbedtls_x509_dn_gets(subject,sizeof(subject),&c->subject);
        LOG_E("OTA","  trusted root [%s]",subject);
    }
    if (rootsParse>=0 && chainParse>=0) {
        uint32_t flags=0;
        const int verified=mbedtls_x509_crt_verify(&chain,&roots,nullptr,host.c_str(),&flags,logVerifiedCert,nullptr);
        char info[192]={};
        if (flags) { mbedtls_x509_crt_verify_info(info,sizeof(info),"",flags); for (char* c=info; *c; ++c) if (*c=='\n') *c=' '; }
        LOG_E("OTA","TLS diag result=%d flags=0x%08x %s",verified,(unsigned)flags,info);
    }
    mbedtls_x509_crt_free(&chain); mbedtls_x509_crt_free(&roots);
}

// Referenced by sendInfo so the hardware marker is retained by the linker.
extern "C" const char carledHardwareMarker[] = "CARLED_HW:" HARDWARE_REV;
extern "C" const char carledFirmwareMarker[] = "CARLED_FW:" FIRMWARE_VERSION;
static String deviceId() {
    uint8_t mac[6]; esp_efuse_mac_get_default(mac);
    char text[13]; snprintf(text,sizeof(text),"%02X%02X%02X%02X%02X%02X",mac[0],mac[1],mac[2],mac[3],mac[4],mac[5]);
    return String(text);
}
#if CARLED_OTA_CAN_DEMO == 2
static String demoImageKey(const esp_partition_t* partition) {
    return String(partition->address, HEX) + ":" + FIRMWARE_VERSION;
}
#endif
static void emit(const char* state,int progress,const String& id,const char* error="") {
    JsonDocument doc; doc["event"]="ota_status"; doc["state"]=state;
    doc["progress"]=progress; doc["request_id"]=id; doc["error"]=error;
    String json; serializeJson(doc,json); BleManager::getInstance().sendStatusNotification(json);
}
OtaManager& OtaManager::getInstance() { static OtaManager manager; return manager; }
void OtaManager::rotateNonce() {
    uint8_t bytes[16]; esp_fill_random(bytes,sizeof(bytes)); char hex[33];
    for (int i=0;i<16;++i) snprintf(hex+i*2,3,"%02x",bytes[i]);
    nonce=hex;
}
void OtaManager::earlyBoot() {
    // App-level recovery with a stock bootloader. Recovery before setup requires
    // an IDF bootloader compiled with CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE.
    Preferences prefs; if (!prefs.begin("ota_state",false)) return;
    uint32_t target=prefs.getUInt("target",0);
    const auto* running=esp_ota_get_running_partition();
    if (target && running && target==running->address) {
        if (prefs.getBool("attempted",false)) {
            uint32_t previous=prefs.getUInt("previous",0);
            auto it=esp_partition_find(ESP_PARTITION_TYPE_APP,ESP_PARTITION_SUBTYPE_ANY,nullptr);
            while (it) {
                const auto* p=esp_partition_get(it);
                if (p->address==previous && p->address!=target && esp_ota_set_boot_partition(p)==ESP_OK) {
                    prefs.clear(); prefs.end(); esp_partition_iterator_release(it); ESP.restart(); return;
                }
                it=esp_partition_next(it);
            }
        } else prefs.putBool("attempted",true);
    } else if (target) prefs.clear();
    prefs.end();
}
void OtaManager::init() {
    rotateNonce();
    healthySince = millis();
    bootReport=String("reset=")+resetName(esp_reset_reason());
    const uint8_t lastStage=rtcStage&0xff;
    if (rtcStageMagic==STAGE_MAGIC && lastStage!=STAGE_IDLE && lastStage<=STAGE_REBOOT) {
        bootReport+=String(", previous OTA stopped at ")+STAGE_NAMES[lastStage]+" "+String(rtcStage>>8)+"%";
    }
    rtcStageMagic=STAGE_MAGIC; rtcStage=STAGE_IDLE;
    LOG_W("OTA","boot: %s",bootReport.c_str());
#if CARLED_OTA_CAN_DEMO == 2
    const auto* running = esp_ota_get_running_partition();
    Preferences prefs;
    if (running && prefs.begin("ota_state", true)) {
        demoUpdateConfirmed = prefs.getString("can_demo") == demoImageKey(running);
        prefs.end();
    }
#endif
}
void OtaManager::sendInfo(const String& id) {
    JsonDocument doc; doc["event"]="ota_info"; doc["request_id"]=id;
    doc["device_id"]=deviceId(); doc["version"]=carledFirmwareMarker+10; doc["hardware"]=carledHardwareMarker+10;
    doc["nonce"]=nonce; doc["wifi"]=WifiManager::getInstance().isConnected();
    doc["configured"]=String(OTA_API_BASE).startsWith("https://") && strlen(OTA_ROOT_CA)>0;
    doc["busy"]=busy.load();
    doc["healthy"]=healthySince==0;
    doc["last_reset"]=bootReport;
    // Repeated here because the serial monitor usually reconnects after the boot lines.
    if (!busy.load()) LOG_I("OTA","boot: %s",bootReport.c_str());
    String json; serializeJson(doc,json); BleManager::getInstance().sendStatusNotification(json);
}
void OtaManager::start(const String& capability,const String& id) {
    if (busy.exchange(true)) { emit("error",0,id,"ota_busy"); return; }
    if (capability.length()!=64 || id.length()>36) { busy=false; emit("error",0,id,"invalid_request"); return; }
    for (unsigned i=0;i<capability.length();++i) if (!isxdigit(capability[i])) { busy=false; emit("error",0,id,"invalid_token"); return; }
    if (!String(OTA_API_BASE).startsWith("https://") || strlen(OTA_ROOT_CA)==0) { busy=false; emit("error",0,id,"ota_not_configured"); return; }
    if (!WifiManager::getInstance().isConnected()) { busy=false; emit("error",0,id,"wifi_required"); return; }
    token=capability; requestId=id; sessionNonce=nonce; rotateNonce();
    progress=0; result=0; lastProgress=-1;
    // Priority 0 = same as IDLE0. The TLS handshake runs several seconds of uninterrupted
    // ECDSA P-384 maths; at priority 1 it starved IDLE0 and the task watchdog (5 s)
    // rebooted the chip mid-handshake. At equal priority FreeRTOS time-slices the two,
    // so IDLE0 still feeds the watchdog; Wi-Fi/BLE tasks keep their higher priority.
    if (xTaskCreatePinnedToCore(worker,"https_ota",12288,this,tskIDLE_PRIORITY,nullptr,0)!=pdPASS) {
        token=""; busy=false; emit("error",0,id,"out_of_memory");
    } else emit("starting",0,id);
}
void OtaManager::worker(void* arg) { static_cast<OtaManager*>(arg)->run(); vTaskDelete(nullptr); }
void OtaManager::fail(const char* code) {
    LOG_E("OTA","failed: %s",code);
    rtcStage=STAGE_IDLE;
    snprintf(failure,sizeof(failure),"%s",code); result.store(1);
}
void OtaManager::run() {
    // Give the LED task a frame to release the projection buffers before TLS allocates.
    delay(50);
    setStage(STAGE_CLOCK);
    if (time(nullptr)<1700000000) {
        configTime(0,0,"pool.ntp.org","time.google.com"); unsigned long started=millis();
        while (time(nullptr)<1700000000 && millis()-started<15000) delay(100);
        if (time(nullptr)<1700000000) { fail("clock_sync_failed"); return; }
    }
    WiFiClientSecure tls; tls.setCACert(OTA_ROOT_CA); tls.setHandshakeTimeout(15);
    HTTPClient http; http.setConnectTimeout(15000); http.setTimeout(15000);
    http.useHTTP10(true);
    http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
    // Reports why a request failed (TLS code, HTTP status or bad length) instead of
    // one generic code, so the app and serial log show the real cause.
    auto rejectRequest=[&](const char* stage,int status,int length,long expected) {
        char code[48];
        if (status<0) {
            char detail[96]={};
            const int tlsError=tls.lastError(detail,sizeof(detail));
            // TLS needs ~40 KB of contiguous heap; low numbers here mean an allocation failure.
            LOG_E("OTA","%s request failed: %s (http=%d tls=%d %s) heap=%u maxBlock=%u",stage,
                  HTTPClient::errorToString(status).c_str(),status,tlsError,detail,
                  (unsigned)ESP.getFreeHeap(),(unsigned)ESP.getMaxAllocHeap());
            if (tlsError==-9984) diagnoseCertificateChain();
            if (tlsError) snprintf(code,sizeof(code),"%s_tls_%d",stage,tlsError);
            else snprintf(code,sizeof(code),"%s_conn_%d",stage,status);
        } else if (status!=200) {
            LOG_E("OTA","%s HTTP %d",stage,status);
            snprintf(code,sizeof(code),"%s_http_%d",stage,status);
        } else {
            LOG_E("OTA","%s bad length %d (expected %ld)",stage,length,expected);
            snprintf(code,sizeof(code),"%s_len_%d",stage,length);
        }
        http.end(); fail(code);
    };
    String path=String(OTA_API_BASE)+"/api/firmware/downloads/"+token;
    setStage(STAGE_MANIFEST);
    if (!http.begin(tls,path+"/manifest")) { fail("https_failed"); return; }
    int status=http.GET();
    if (status!=200 || http.getSize()==0 || http.getSize()>2048) {
        rejectRequest("manifest",status,http.getSize(),2048); return;
    }
    // Jackson responses need not carry Content-Length. HTTP/1.0 avoids chunk
    // framing; HTTPClient reads until close when the JSON size is unknown.
    String manifest=http.getString(); http.end();
    if (manifest.length()>2048) { fail("manifest_rejected"); return; }
    JsonDocument doc; auto parsed=deserializeJson(doc,manifest);
    JsonObject data=doc["data"]; String expectedHash=data["sha256"]|""; String version=data["version"]|"";
    size_t size=data["size"]|0;
    if (parsed || String(data["deviceId"]|"")!=deviceId() || String(data["nonce"]|"")!=sessionNonce
            || version==FIRMWARE_VERSION || expectedHash.length()!=64) {
        fail("manifest_mismatch"); return;
    }
    const auto* partition=esp_ota_get_next_update_partition(nullptr);
    if (!partition || size<288 || size>partition->size) { fail("image_too_large"); return; }
    LOG_I("OTA","manifest ok: version %s, %u bytes",version.c_str(),(unsigned)size);
    setStage(STAGE_BINARY_REQUEST);
    if (!http.begin(tls,path+"/binary")) { fail("https_failed"); return; }
    status=http.GET();
    if (status!=200 || http.getSize()!=(int)size) {
        rejectRequest("download",status,http.getSize(),(long)size); return;
    }
    setStage(STAGE_FLASH_BEGIN);
    esp_ota_handle_t handle;
    // Passing the image size makes esp_ota_begin erase ~1.4 MB in one go (several
    // seconds with the flash cache off), which stalls Bluetooth and the LED driver.
    // Sequential mode erases each 4 KB sector just before it is written instead.
#ifdef OTA_WITH_SEQUENTIAL_WRITES
    const size_t eraseMode=OTA_WITH_SEQUENTIAL_WRITES;
#else
    const size_t eraseMode=size;
#endif
    if (esp_ota_begin(partition,eraseMode,&handle)!=ESP_OK) { http.end(); fail("flash_begin_failed"); return; }
    setStage(STAGE_DOWNLOAD);
    int loggedPercent=0;
    mbedtls_sha256_context sha; mbedtls_sha256_init(&sha); mbedtls_sha256_starts_ret(&sha,0);
    uint8_t buffer[1024]; size_t received=0; unsigned long lastData=millis(),startTime=millis();
    bool failed=false; const char* error="download_interrupted"; auto stream=http.getStreamPtr();
    while (received<size) {
        int available=stream->available();
        if (millis()-startTime>300000) { failed=true; break; }
        if (available>0) {
            size_t count=stream->readBytes(buffer,std::min(sizeof(buffer),std::min((size_t)available,size-received)));
            if (!count) { failed=true; break; }
            if (received==0) {
                while (count<288 && millis()-lastData<15000) {
                    size_t extra=stream->readBytes(buffer+count,288-count); if (!extra) break; count+=extra;
                }
                if (count<288 || buffer[0]!=0xe9) {
                    failed=true; error="invalid_esp_image"; break;
                }
            }
            if (mbedtls_sha256_update_ret(&sha,buffer,count)!=0 || esp_ota_write(handle,buffer,count)!=ESP_OK) {
                failed=true; error="flash_write_failed"; break;
            }
            received+=count; lastData=millis(); progress=(received*100)/size;
            if (progress.load()>=loggedPercent+10) { loggedPercent=progress.load()/10*10; setStage(STAGE_DOWNLOAD,loggedPercent); }
        } else if (!http.connected() || millis()-lastData>15000 || millis()-startTime>300000) { failed=true; break; }
        delay(1);
    }
    setStage(STAGE_FINALIZE,progress.load());
    uint8_t digest[32]; mbedtls_sha256_finish_ret(&sha,digest); mbedtls_sha256_free(&sha); http.end();
    char actual[65]; for (int i=0;i<32;++i) snprintf(actual+i*2,3,"%02x",digest[i]);
    if (failed || received!=size || expectedHash!=actual) { esp_ota_abort(handle); fail(failed?error:"checksum_mismatch"); return; }
    if (esp_ota_end(handle)!=ESP_OK) { fail("invalid_esp_image"); return; }
    Preferences prefs; if (!prefs.begin("ota_state",false)) { fail("state_write_failed"); return; }
    bool saved=prefs.putUInt("previous",esp_ota_get_running_partition()->address)>0
            && prefs.putUInt("target",partition->address)>0 && prefs.putBool("attempted",false)>0;
    prefs.end();
    if (!saved || esp_ota_set_boot_partition(partition)!=ESP_OK) { fail("boot_switch_failed"); return; }
    setStage(STAGE_REBOOT,100);
    result.store(2);
}
void OtaManager::update() {
    if (!busy && healthySince && millis()-healthySince>15000) {
        esp_ota_img_states_t state;
        const auto* running = esp_ota_get_running_partition();
        if (esp_ota_get_state_partition(running, &state) == ESP_OK
                && state == ESP_OTA_IMG_PENDING_VERIFY
                && esp_ota_mark_app_valid_cancel_rollback() != ESP_OK) {
            healthySince = millis();
            return;
        }
        Preferences prefs;
        if (prefs.begin("ota_state", false)) {
#if CARLED_OTA_CAN_DEMO == 2
            if (running && prefs.getUInt("target", 0) == running->address
                    && prefs.getBool("attempted", false)) {
                demoUpdateConfirmed = prefs.putString("can_demo", demoImageKey(running)) > 0;
            }
#endif
            // Only remove keys that exist; Preferences logs an error for missing ones.
            for (const char* key : {"target","previous","attempted"}) {
                if (prefs.isKey(key)) prefs.remove(key);
            }
            prefs.end();
        }
        healthySince=0;
    }
    if (!busy) return;
    int finished=result.load();
    if (finished==1) { emit("error",progress,requestId,failure); token=""; busy=false; result=0; }
    else if (finished==2) { emit("rebooting",100,requestId); delay(700); ESP.restart(); }
    else if (progress.load()/5!=lastProgress/5 || lastProgress<0) { lastProgress=progress.load(); emit("downloading",lastProgress,requestId); }
}
