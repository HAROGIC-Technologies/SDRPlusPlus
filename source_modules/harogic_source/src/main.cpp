#include <imgui.h>
#include <module.h>
#include <gui/gui.h>
#include <gui/smgui.h>
#include <signal_path/signal_path.h>
#include <core.h>
#include <utils/optionlist.h>
#include <htra_api.h>
#include <atomic>
#include <chrono>
#include <mutex>
#include <thread>
#include <cstdio>

#define HTRA_LOG_API_ERROR(api, ret) flog::error("Harogic API {} failed at {}:{} ({}): {}", api, __FILE__, __LINE__, __func__, ret)
#define HTRA_LOG_API_WARN(api, ret)  flog::warn("Harogic API {} warning at {}:{} ({}): {}", api, __FILE__, __LINE__, __func__, ret)

SDRPP_MOD_INFO{
    /* Name:            */ "harogic_source",
    /* Description:     */ "harogic Source Module",
    /* Author:          */ "Ryzerth",
    /* Version:         */ 0, 1, 0,
    /* Max instances    */ -1
};

#define CONCAT(a, b) ((std::string(a) + b).c_str())

class HarogicSourceModule : public ModuleManager::Instance {
public:
    HarogicSourceModule(std::string name) {
        this->name = name;

        sampleRate = 61440000.0 * 2.0;

        handler.ctx = this;
        handler.selectHandler = menuSelected;
        handler.deselectHandler = menuDeselected;
        handler.menuHandler = menuHandler;
        handler.startHandler = start;
        handler.stopHandler = stop;
        handler.tuneHandler = tune;
        handler.stream = &stream;

        // Refresh devices
        refresh();

        // Select first (TODO: Select from config)
        select("");

        sigpath::sourceManager.registerSource("Harogic", &handler);
    }

    ~HarogicSourceModule() {
    }

    void postInit() {}

    void enable() {
        enabled = true;
    }

    void disable() {
        enabled = false;
    }

    bool isEnabled() {
        return enabled;
    }

private:
    bool makeBootProfile(BootProfile_TypeDef& bootProfile, bool forStreaming) {
        bootProfile = {};

        if (interfaceId == 0) {
            bootProfile.PhysicalInterface = PhysicalInterface_TypeDef::USB;
            bootProfile.DevicePowerSupply = DevicePowerSupply_TypeDef::USBPortAndPowerPort;

            return true;
        }

        unsigned int ip[4] = {};
        char extra = 0;

        int count = std::sscanf(
            ethIPAddress,
            "%3u.%3u.%3u.%3u%c",
            &ip[0], &ip[1], &ip[2], &ip[3], &extra);

        if (count != 4 ||
            ip[0] > 255 || ip[1] > 255 ||
            ip[2] > 255 || ip[3] > 255 ||
            ethRemotePort < 1 || ethRemotePort > 65535) {
            flog::error("Invalid ETH IPv4 address or port");
            return false;
        }

        bootProfile.PhysicalInterface = PhysicalInterface_TypeDef::ETH;
        bootProfile.DevicePowerSupply = DevicePowerSupply_TypeDef::USBPortAndPowerPort;
        bootProfile.ETH_IPVersion = IPVersion_TypeDef::IPv4;

        for (int i = 0; i < 4; i++) {
            bootProfile.ETH_IPAddress[i] = static_cast<uint8_t>(ip[i]);
        }

        bootProfile.ETH_RemotePort = static_cast<uint16_t>(ethRemotePort);
        bootProfile.ETH_ReadTimeOut = 5000;

        return true;
    }
    void refresh() {
        devices.clear();

        BootProfile_TypeDef profile = {};
        if (!makeBootProfile(profile, false)) {
            selectedSerial.clear();
            return;
        }

        void* dev = nullptr;
        BootInfo_TypeDef binfo = {};

        std::lock_guard<std::mutex> lck(apiMtx);

        int deviceCount = (interfaceId == 0) ? 128 : 1;

        for (int i = 0; i < deviceCount; i++) {
            int ret = Device_Open(&dev, i, &profile, &binfo);
            if (ret != APIRETVAL_NoError && ret != -49) {
                if (interfaceId == 1) {
                    HTRA_LOG_API_ERROR("Device_Open", ret);
                }
                break;
            }

            char serial[64];
            sprintf(serial, "%" PRIX64, binfo.DeviceInfo.DeviceUID);

            devices.define(serial, serial, i);

            Device_Close(&dev);
        }
    }

    void select(const std::string& serial) {
        // If there are no devices, give up
        if (devices.empty()) {
            selectedSerial.clear();
            return;
        }

        // If the serial was not found, select the first available serial
        if (!devices.keyExists(serial)) {
            select(devices.key(0));
            return;
        }

        // Get the menu ID
        devId = devices.keyId(serial);
        selectedDevIndex = devices.value(devId);

        // Set up the device parameters
        BootProfile_TypeDef bprofile = {};
        if (!makeBootProfile(bprofile, false)) {
            selectedSerial.clear();
            return;
        }

        // Working variables
        BootInfo_TypeDef binfo;

        // Attempt to open the device by ID
        void* dev;
        {
            std::lock_guard<std::mutex> lck(apiMtx);
            int ret = Device_Open(&dev, selectedDevIndex, &bprofile, &binfo);
            if (ret != APIRETVAL_NoError && ret != -49) {
                HTRA_LOG_API_ERROR("Device_Open", ret);
                return;
            }

            // Get the default streaming parameters to query some info
            IQS_Profile_TypeDef profile;
            ret = IQS_ProfileDeInit(&dev, &profile);
            if (ret < 0) {
                HTRA_LOG_API_ERROR("IQS_ProfileDeInit", ret);
                Device_Close(&dev);
                return;
            }

            // Compute all available samplerates
            samplerates.clear();
            for (int i = 0; i < 8; i++) {
                double sr = profile.NativeIQSampleRate_SPS / (double)(1 << i);
                char buf[128];
                sprintf(buf, "%.02fMHz", sr / 1e6);
                samplerates.define(1 << i, buf, sr);
            }

            // Close the device
            ret = Device_Close(&dev);
            if (ret < 0) {
                HTRA_LOG_API_ERROR("Device_Close", ret);
            }
        }

        // Define RX ports
        rxPorts.clear();
        rxPorts.define("external", "External", ExternalPort);
        rxPorts.define("internal", "Internal", InternalPort);
        rxPorts.define("ant", "ANT", ANT_Port);
        rxPorts.define("tr", "T/R", TR_Port);
        rxPorts.define("swr", "SWR", SWR_Port);
        rxPorts.define("int", "INT", INT_Port);

        // Define gain strategies
        gainStategies.clear();
        gainStategies.define("lowNoise", "Low Noise", LowNoisePreferred);
        gainStategies.define("highLinearity", "High Linearity", HighLinearityPreferred);

        // Define preamplifier modes
        preampModes.clear();
        preampModes.define("auto", "Auto", AutoOn);
        preampModes.define("off", "Off", ForcedOff);

        // Define LO modes
        loModes.clear();
        loModes.define("auto", "Auto", LOOpt_Auto);
        loModes.define("speed", "Speed", LOOpt_Speed);
        loModes.define("spurs", "Spurs", LOOpt_Spur);
        loModes.define("phaseNoise", "Phase Noise", LOOpt_PhaseNoise);

        // TODO: Load configuration
        sampleRate = samplerates.value(0);
        refLvl = 0;
        portId = rxPorts.valueId(ExternalPort);
        gainStratId = gainStategies.valueId(LowNoisePreferred);
        preampModeId = preampModes.valueId(AutoOn);
        ifAgc = false;
        loModeId = loModes.valueId(LOOpt_Auto);

        // Update the samplerate
        core::setInputSampleRate(sampleRate);

        // Save serial number
        selectedSerial = serial;
    }

    static void menuSelected(void* ctx) {
        HarogicSourceModule* _this = (HarogicSourceModule*)ctx;
        core::setInputSampleRate(_this->sampleRate);
        flog::info("HarogicSourceModule '{0}': Menu Select!", _this->name);
    }

    static void menuDeselected(void* ctx) {
        HarogicSourceModule* _this = (HarogicSourceModule*)ctx;
        flog::info("HarogicSourceModule '{0}': Menu Deselect!", _this->name);
    }

    static void start(void* ctx) {
        HarogicSourceModule* _this = (HarogicSourceModule*)ctx;
        if (_this->running) { return; }
        if (_this->devices.empty() || _this->selectedSerial.empty()) {
            flog::error("No Harogic device selected. Click Refresh first.");
            return;
        }

        // Set up the device parameters
        BootProfile_TypeDef bprofile = {};
        if (!_this->makeBootProfile(bprofile, true)) {
            return;
        }

        // Working variables
        BootInfo_TypeDef binfo;

        int ret;
        IQS_StreamInfo_TypeDef info;
        {
            std::lock_guard<std::mutex> lck(apiMtx);

            // Attempt to open the device by ID
            ret = Device_Open(&_this->openDev, _this->selectedDevIndex, &bprofile, &binfo);
            if (ret != APIRETVAL_NoError && ret != -49) {
                HTRA_LOG_API_ERROR("Device_Open", ret);
                return;
            }

            // Get the decimation amount
            int dec = _this->samplerates.key(_this->samplerates.valueId(_this->sampleRate));
            flog::debug("Using decimation factor: {}", dec);

            // Decide to use either 8 or 16bit samples
            _this->sampsInt8 = (_this->sampleRate > 64e6);

            // Get the default configuration
            ret = IQS_ProfileDeInit(&_this->openDev, &_this->profile);
            if (ret < 0) {
                HTRA_LOG_API_ERROR("IQS_ProfileDeInit", ret);
                Device_Close(&_this->openDev);
                return;
            }

            // Automatic configuration
            _this->profile.Atten = -1;
            _this->profile.BusTimeout_ms = 100;
            _this->profile.TriggerSource = Bus;
            _this->profile.TriggerMode = Adaptive;
            _this->profile.DataFormat = _this->sampsInt8 ? Complex8bit : Complex16bit;

            // User selectable config
            _this->profile.CenterFreq_Hz = _this->freq;
            _this->profile.RefLevel_dBm = _this->refLvl;
            _this->profile.DecimateFactor = dec;
            _this->profile.RxPort = _this->rxPorts.value(_this->portId);
            _this->profile.GainStrategy = _this->gainStategies.value(_this->gainStratId);
            _this->profile.Preamplifier = _this->preampModes.value(_this->preampModeId);
            _this->profile.EnableIFAGC = _this->ifAgc;
            _this->profile.LOOptimization = _this->loModes.value(_this->loModeId);

            // Apply the configuration
            ret = IQS_Configuration(&_this->openDev, &_this->profile, &_this->profile, &info);
            _this->logProfile("Start profile");

            if (ret < 0) {
                HTRA_LOG_API_ERROR("IQS_Configuration", ret);
                Device_Close(&_this->openDev);
                return;
            }
            _this->logStreamInfo("Start stream info", info);

            // Start the stream
            ret = IQS_BusTriggerStart(&_this->openDev);
            if (ret < 0) {
                HTRA_LOG_API_ERROR("IQS_BusTriggerStart", ret);
                Device_Close(&_this->openDev);
                return;
            }
        }

        // Save the stream configuration
        _this->bufferSize = info.PacketSamples;
        flog::debug("Got buffer size: {}", _this->bufferSize);

        // Start worker
        _this->startWorker();

        _this->running = true;
        flog::info("HarogicSourceModule '{0}': Start!", _this->name);
    }

    static void stop(void* ctx) {
        HarogicSourceModule* _this = (HarogicSourceModule*)ctx;
        if (!_this->running) { return; }
        _this->running = false;

        // Stop worker
        _this->stopWorker();

        {
            std::lock_guard<std::mutex> lck(apiMtx);

            // Stop the stream
            int ret = IQS_BusTriggerStop(&_this->openDev);
            if (ret < 0) {
                HTRA_LOG_API_WARN("IQS_BusTriggerStop", ret);
            }

            // Close the device
            ret = Device_Close(&_this->openDev);
            if (ret < 0) {
                HTRA_LOG_API_ERROR("Device_Close", ret);
            }
        }

        flog::info("HarogicSourceModule '{0}': Stop!", _this->name);
    }

    static void tune(double freq, void* ctx) {
        HarogicSourceModule* _this = (HarogicSourceModule*)ctx;
        if (_this->running) {
            // Update the frequency in the configuration
            _this->profile.CenterFreq_Hz = freq;
            _this->applyProfile();
        }
        _this->freq = freq;
        flog::info("HarogicSourceModule '{0}': Tune: {1}!", _this->name, freq);
    }

    static void menuHandler(void* ctx) {
        HarogicSourceModule* _this = (HarogicSourceModule*)ctx;

        if (_this->running) { SmGui::BeginDisabled(); }
        bool connectionChanged = false;

        SmGui::LeftLabel("Interface");
        SmGui::FillWidth();
        SmGui::ForceSync();
        if (SmGui::Combo(
                CONCAT("##_harogic_interface_", _this->name),
                &_this->interfaceId,
                "USB\0ETH\0")) {
            connectionChanged = true;
        }

        if (_this->interfaceId == 1) {
            SmGui::LeftLabel("Device IP");
            SmGui::FillWidth();
            SmGui::ForceSync();
            if (SmGui::InputText(
                    CONCAT("##_harogic_eth_ip_", _this->name),
                    _this->ethIPAddress,
                    sizeof(_this->ethIPAddress))) {
                connectionChanged = true;
            }

            SmGui::LeftLabel("Device Port");
            SmGui::FillWidth();
            SmGui::ForceSync();
            if (SmGui::InputInt(
                    CONCAT("##_harogic_eth_port_", _this->name),
                    &_this->ethRemotePort,
                    0, 0)) {
                connectionChanged = true;
            }
        }

        if (connectionChanged) {
            _this->devices.clear();
            _this->samplerates.clear();
            _this->selectedSerial.clear();
            _this->devId = 0;
            _this->srId = 0;
        }

        SmGui::FillWidth();
        SmGui::ForceSync();
        if (SmGui::Combo(CONCAT("##_harogic_dev_sel_", _this->name), &_this->devId, _this->devices.txt)) {
            _this->select(_this->devices.key(_this->devId));
            core::setInputSampleRate(_this->sampleRate);
            // TODO: Save
        }

        if (SmGui::Combo(CONCAT("##_harogic_sr_sel_", _this->name), &_this->srId, _this->samplerates.txt)) {
            _this->sampleRate = _this->samplerates.value(_this->srId);
            core::setInputSampleRate(_this->sampleRate);
            // TODO: Save
        }

        SmGui::SameLine();
        SmGui::FillWidth();
        SmGui::ForceSync();
        if (SmGui::Button(CONCAT("Refresh##_harogic_refr_", _this->name))) {
            _this->refresh();
            _this->select(_this->selectedSerial);
            core::setInputSampleRate(_this->sampleRate);
        }

        if (_this->running) { SmGui::EndDisabled(); }

        SmGui::LeftLabel("RX Port");
        SmGui::FillWidth();
        if (SmGui::Combo(CONCAT("##_harogic_port_", _this->name), &_this->portId, _this->rxPorts.txt)) {
            if (_this->running) {
                _this->profile.RxPort = _this->rxPorts.value(_this->portId);
                _this->applyProfile();
            }
            // TODO: Save
        }

        SmGui::LeftLabel("LO Mode");
        SmGui::FillWidth();
        if (SmGui::Combo(CONCAT("##_lo_mode_", _this->name), &_this->loModeId, _this->loModes.txt)) {
            if (_this->running) {
                _this->profile.LOOptimization = _this->loModes.value(_this->loModeId);
                _this->applyProfile();
            }
            // TODO: Save
        }

        SmGui::LeftLabel("Gain Mode");
        SmGui::FillWidth();
        if (SmGui::Combo(CONCAT("##_harogic_gain_mode_", _this->name), &_this->gainStratId, _this->gainStategies.txt)) {
            if (_this->running) {
                _this->profile.GainStrategy = _this->gainStategies.value(_this->gainStratId);
                _this->applyProfile();
            }
            // TODO: Save
        }

        SmGui::LeftLabel("Preamp Mode");
        SmGui::FillWidth();
        if (SmGui::Combo(CONCAT("##_harogic_preamp_mode_", _this->name), &_this->preampModeId, _this->preampModes.txt)) {
            if (_this->running) {
                _this->profile.Preamplifier = _this->preampModes.value(_this->preampModeId);
                _this->applyProfile();
            }
            // TODO: Save
        }

        SmGui::LeftLabel("Reference");
        SmGui::FillWidth();
        if (SmGui::SliderInt(CONCAT("##_harogic_ref_", _this->name), &_this->refLvl, _this->minRef, _this->maxRef)) {
            if (_this->running) {
                _this->profile.RefLevel_dBm = _this->refLvl;
                _this->applyProfile();
            }
            // TODO: Save
        }

        if (SmGui::Checkbox(CONCAT("IF AGC##_harogic_if_agc_", _this->name), &_this->ifAgc)) {
            if (_this->running) {
                _this->profile.EnableIFAGC = _this->ifAgc;
                _this->applyProfile();
            }
            // TODO: Save
        }
    }

    void applyProfile() {
        stopWorker();

        std::lock_guard<std::mutex> lck(apiMtx);

        int ret = IQS_BusTriggerStop(&openDev);
        if (ret < 0) {
            HTRA_LOG_API_WARN("IQS_BusTriggerStop", ret);
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(20));

        // Configure the device
        IQS_StreamInfo_TypeDef info;
        ret = IQS_Configuration(&openDev, &profile, &profile, &info);
        logProfile("Apply profile");
        if (ret < 0) {
            HTRA_LOG_API_ERROR("IQS_Configuration", ret);
            running = false;
            return;
        }
        logStreamInfo("Apply stream info", info);

        bufferSize = info.PacketSamples;

        // Re-trigger the stream
        ret = IQS_BusTriggerStart(&openDev);
        if (ret < 0) {
            HTRA_LOG_API_ERROR("IQS_BusTriggerStart", ret);
            running = false;
            return;
        }

        startWorker();
    }

    void worker() {
        // Allocate sample buffer
        int realSamps = bufferSize * 2;
        IQStream_TypeDef iqs;

        // Define number of buffers per swap to maintain 200 fps
        int maxBufCount = STREAM_BUFFER_SIZE / bufferSize;
        int bufCount = (sampleRate / bufferSize) / 200;
        if (bufCount <= 0) { bufCount = 1; }
        if (bufCount > maxBufCount) { bufCount = maxBufCount; }
        int count = 0;
        int busDataErrors = 0;

        flog::debug("Swapping will be done {} buffers at a time", bufCount);

        // Worker loop
        while (run) {
            // Read samples
            int ret;
            {
                std::lock_guard<std::mutex> lck(apiMtx);
                ret = IQS_GetIQStream_PM1(&openDev, &iqs);
            }
            if (ret < 0) {
                if (ret == APIRETVAL_WARNING_BusTimeOut) {
                    flog::warn("Stream timed out");
                    continue;
                }
                else if (ret <= APIRETVAL_WARNING_IFOverflow && ret >= APIRETVAL_WARNING_ADCConfigError) {
                    // Just warnings, do nothing
                }
                else {
                    if (ret == APIRETVAL_ERROR_BusDataError && busDataErrors++ < 5) {
                        HTRA_LOG_API_WARN("IQS_GetIQStream_PM1", ret);
                        continue;
                    }
                    HTRA_LOG_API_ERROR("IQS_GetIQStream_PM1", ret);
                    break;
                }
            }
            else {
                busDataErrors = 0;
            }

            // Convert them to floating point
            if (sampsInt8) {
                volk_8i_s32f_convert_32f((float*)&stream.writeBuf[(count++) * bufferSize], (int8_t*)iqs.AlternIQStream, 128.0f, realSamps);
            }
            else {
                volk_16i_s32f_convert_32f((float*)&stream.writeBuf[(count++) * bufferSize], (int16_t*)iqs.AlternIQStream, 32768.0f, realSamps);
            }

            // Send them off if we have enough
            if (count >= bufCount) {
                count = 0;
                if (!stream.swap(bufferSize * bufCount)) { break; }
            }
        }
    }

    void startWorker() {
        run = true;
        workerThread = std::thread(&HarogicSourceModule::worker, this);
    }

    void stopWorker() {
        run = false;
        stream.stopWriter();
        if (workerThread.joinable()) { workerThread.join(); }
        stream.clearWriteStop();
    }

    void logProfile(const char* prefix) {
        flog::info("{}: freq={} ref={} dec={} packet-trigger={} mode={} fmt={} sr={}",
                   prefix,
                   profile.CenterFreq_Hz,
                   profile.RefLevel_dBm,
                   profile.DecimateFactor,
                   profile.TriggerLength,
                   (int)profile.TriggerMode,
                   (int)profile.DataFormat,
                   profile.NativeIQSampleRate_SPS);
    }

    void logStreamInfo(const char* prefix, const IQS_StreamInfo_TypeDef& info) {
        flog::info("{}: iq_sr={} bw={} packet_samples={} packet_bytes={} stream_samples={} stream_bytes={}",
                   prefix,
                   info.IQSampleRate,
                   info.Bandwidth,
                   info.PacketSamples,
                   info.PacketDataSize,
                   info.StreamSamples,
                   info.StreamDataSize);
    }

    std::string name;
    bool enabled = true;
    dsp::stream<dsp::complex_t> stream;
    double sampleRate;
    SourceManager::SourceHandler handler;
    bool running = false;
    double freq = 100000000.0;

    OptionList<std::string, int> devices;
    OptionList<int, double> samplerates;
    OptionList<std::string, RxPort_TypeDef> rxPorts;
    OptionList<std::string, GainStrategy_TypeDef> gainStategies;
    OptionList<std::string, PreamplifierState_TypeDef> preampModes;
    OptionList<std::string, LOOptimization_TypeDef> loModes;
    int devId = 0;
    int srId = 0;
    int refLvl = -30;
    int minRef = -100;
    int maxRef = 7;
    int portId = 0;
    int gainStratId = 0;
    int preampModeId = 0;
    int loModeId = 0;
    bool ifAgc = false;
    int interfaceId = 0;
    char ethIPAddress[64] = "192.168.1.100";
    int ethRemotePort = 5000;
    std::string selectedSerial;
    int selectedDevIndex;

    void* openDev;
    IQS_Profile_TypeDef profile;

    int bufferSize;
    std::thread workerThread;
    std::atomic<bool> run = false;
    bool sampsInt8;
    static std::mutex apiMtx;
};

std::mutex HarogicSourceModule::apiMtx;

MOD_EXPORT void _INIT_() {
    // Nothing here
}

MOD_EXPORT ModuleManager::Instance* _CREATE_INSTANCE_(std::string name) {
    return new HarogicSourceModule(name);
}

MOD_EXPORT void _DELETE_INSTANCE_(void* instance) {
    delete (HarogicSourceModule*)instance;
}

MOD_EXPORT void _END_() {
    // Nothing here
}
