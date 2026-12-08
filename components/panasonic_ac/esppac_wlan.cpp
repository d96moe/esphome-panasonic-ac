#include "esppac_wlan.h"
#include "esppac_commands_wlan.h"

#include <algorithm>

namespace esphome {
namespace panasonic_ac {
namespace WLAN {

static const char *const TAG = "panasonic_ac.dnskp11";

void PanasonicACWLAN::setup() {
  PanasonicAC::setup();

  ESP_LOGD(TAG, "Using DNSK-P11 protocol via CN-WLAN");
}

void PanasonicACWLAN::loop() {
  if (this->state_ != ACState::Ready) {
    handle_init_packets();  // Handle initialization packets separate from normal packets

    if (millis() - this->init_time_ > INIT_FAIL_TIMEOUT) {
      this->state_ = ACState::Failed;
      mark_failed();
      return;
    }
  }

  if (millis() - this->last_read_ > READ_TIMEOUT &&
      !this->rx_buffer_.empty())  // Check if our read timed out and we received something
  {
    log_packet(this->rx_buffer_);

    // Check for defrost status packet
    if (this->rx_buffer_[0] == 0x70 && this->rx_buffer_.size() >= 15) {
      bool defrost = (this->rx_buffer_[14] == 0x02);
      update_defrost(defrost);
      this->rx_buffer_.clear();
      return;
    }

    if (!verify_packet())  // Verify length, header, counter and checksum
      return;

    this->waiting_for_response_ =
        false;  // Set that we are not waiting for a response anymore since we received a valid one
    this->last_packet_received_ = millis();  // Set the time at which we received our last packet

    if (this->state_ == ACState::Ready || this->state_ == ACState::FirstPoll ||
        this->state_ == ACState::HandshakeEnding)  // Parse regular packets
    {
      handle_packet();  // Handle regular packet
    } else              // Parse handshake packets
    {
      handle_handshake_packet();  // Not initialized yet, handle handshake packet
    }

    this->rx_buffer_.clear();  // Reset buffer
  }

  PanasonicAC::read_data();

  handle_resend();  // Handle packets that need to be resent

  handle_poll();  // Handle sending poll packets
}

/*
 * ESPHome control request
 */

void PanasonicACWLAN::control(const climate::ClimateCall &call) {
  if (this->state_ != ACState::Ready)
    return;

  if (call.get_mode().has_value()) {
    ESP_LOGV(TAG, "Requested mode change");
    if (this->heat_8_15_mode_) {
      this->heat_8_15_mode_ = false;
      this->clear_custom_preset_();
      set_value(0x31, (uint8_t)(this->get_heat_8_15_exit_temperature_() * 2));
    }

    // Mode is set explicitly below from the requested value, so no need to restore
    // the saved pre-heat_8_15 mode here.
    switch (*call.get_mode()) {
      case climate::CLIMATE_MODE_COOL:
        set_value(0xB0, 0x42);
        set_value(0x80, 0x30);
        break;
      case climate::CLIMATE_MODE_HEAT:
        set_value(0xB0, 0x43);
        set_value(0x80, 0x30);
        break;
      case climate::CLIMATE_MODE_DRY:
        set_value(0xB0, 0x44);
        set_value(0x80, 0x30);
        break;
      case climate::CLIMATE_MODE_HEAT_COOL:
        set_value(0xB0, 0x41);
        set_value(0x80, 0x30);
        break;
      case climate::CLIMATE_MODE_FAN_ONLY:
        set_value(0xB0, 0x45);
        set_value(0x80, 0x30);
        break;
      case climate::CLIMATE_MODE_OFF:
        set_value(0x80, 0x31);
        break;
      default:
        ESP_LOGV(TAG, "Unsupported mode requested");
        break;
    }

    this->mode =
        *call.get_mode();   // Set mode manually since we won't receive a report from the AC if its the same mode again
    this->publish_state();  // Send this state, will get updated once next poll is executed
  }

  if (call.get_target_temperature().has_value()) {
    ESP_LOGV(TAG, "Requested temperature change");
    float temp = *call.get_target_temperature();
    if (this->heat_8_15_mode_) {
      temp = std::max((float) MIN_TEMPERATURE_HEAT_8_15, std::min((float) MAX_TEMPERATURE_HEAT_8_15, temp));
    }
    set_value(0x31, (uint8_t)(temp * 2));
  }

  if (call.get_fan_mode().has_value()) {
    if (this->heat_8_15_mode_) {
      ESP_LOGW(TAG, "Fan mode change rejected: heat_8_15 preset locks fan to max");
    } else {
      ESP_LOGV(TAG, "Requested fan mode change");

      switch(*call.get_fan_mode()) {
        case climate::CLIMATE_FAN_AUTO:
          set_value(0xB2, 0x41);
          set_value(0xA0, 0x41);
          break;
        case climate::CLIMATE_FAN_LOW:
          set_value(0xB2, 0x41);
          set_value(0xA0, 0x32);
          break;
        case climate::CLIMATE_FAN_MEDIUM:
          set_value(0xB2, 0x41);
          set_value(0xA0, 0x34);
          break;
        case climate::CLIMATE_FAN_HIGH:
          set_value(0xB2, 0x41);
          set_value(0xA0, 0x36);
          break;
        default:
          ESP_LOGV(TAG, "Unsupported fan mode requested");
          break;
      }
    }
  }

  if (call.get_swing_mode().has_value()) {
    ESP_LOGV(TAG, "Requested swing mode change");

    switch (*call.get_swing_mode()) {
      case climate::CLIMATE_SWING_BOTH:
        set_value(0xA1, 0x41);
        break;
      case climate::CLIMATE_SWING_OFF:
        set_value(0xA1, 0x42);
        set_value(0xA4, 0x43);
        set_value(0xA5, 0x43);
        set_value(0x35, 0x42);
        break;
      case climate::CLIMATE_SWING_VERTICAL:
        set_value(0xA1, 0x43);
        set_value(0xA5, 0x43);
        break;
      case climate::CLIMATE_SWING_HORIZONTAL:
        set_value(0xA1, 0x44);
        set_value(0xA4, 0x43);
        break;
      default:
        ESP_LOGV(TAG, "Unsupported swing mode requested");
        break;
    }
  }

  if (call.get_preset().has_value()) {
    ESP_LOGV(TAG, "Requested preset change");
    if (this->heat_8_15_mode_) {
      this->heat_8_15_mode_ = false;
      this->clear_custom_preset_();
      set_value(0x31, (uint8_t)(this->get_heat_8_15_exit_temperature_() * 2));
      this->set_mode_value_(this->get_heat_8_15_exit_mode_());  // Restore mode active before heat_8_15
      this->mode = this->get_heat_8_15_exit_mode_();  // Reflect immediately, same as explicit mode changes above
      this->publish_state();  // Immediately restore normal temp range in UI
    }

    switch (*call.get_preset()) {
      case climate::CLIMATE_PRESET_COMFORT:
        set_value(0xB2, 0x41);
        set_value(0x35, 0x42);
        set_value(0x34, 0x42);
        break;
      case climate::CLIMATE_PRESET_BOOST:
        set_value(0xB2, 0x42);
        set_value(0x35, 0x42);
        set_value(0x34, 0x42);
        break;
      case climate::CLIMATE_PRESET_ECO:
        set_value(0xB2, 0x43);
        set_value(0x35, 0x42);
        set_value(0x34, 0x42);
        break;
      default:
        ESP_LOGV(TAG, "Unsupported preset requested");
    }
  }

  if (this->heat_8_15_preset_enabled_ && call.has_custom_preset() && call.get_custom_preset() == PRESET_HEAT_8_15) {
    ESP_LOGD(TAG, "Setting heat_8_15 preset: HEAT + max fan + temp clamped to 8-15 C");
    set_value(0xB0, 0x43);  // HEAT mode
    set_value(0x80, 0x30);  // Power ON
    set_value(0xB2, 0x41);  // Normal preset (not powerful/eco)
    set_value(0xA0, 0x36);  // Max fan (level 5)
    float clamped_temp = std::max((float) MIN_TEMPERATURE_HEAT_8_15,
                                  std::min((float) MAX_TEMPERATURE_HEAT_8_15, this->target_temperature));
    set_value(0x31, (uint8_t)(clamped_temp * 2));
    this->save_pre_heat_8_15_temperature_();
    this->save_pre_heat_8_15_mode_();
    this->heat_8_15_mode_ = true;
    this->set_custom_preset_(PRESET_HEAT_8_15);
    this->preset = {};
    this->publish_state();  // Immediately show 8-15 C range in UI
  }

  if (this->set_queue_index_ > 0)  // Only send packet if any changes need to be made
  {
    send_set_command();
  }
}

/*
 * Loop handling
 */

void PanasonicACWLAN::handle_poll() {
  if (this->state_ == ACState::Ready && millis() - this->last_packet_sent_ > POLL_INTERVAL) {
    ESP_LOGV(TAG, "Polling AC");
    if (this->key_0x88_text_sensor_ != nullptr)
      send_command(CMD_POLL_0x88, sizeof(CMD_POLL_0x88));
    else
      send_command(CMD_POLL, sizeof(CMD_POLL));
  }
}

void PanasonicACWLAN::handle_init_packets() {
  if (this->state_ == ACState::Initializing) {
    if (millis() - this->init_time_ > INIT_TIMEOUT)  // Handle handshake initialization
    {
      ESP_LOGD(TAG, "Starting handshake [1/16]");
      send_command(CMD_HANDSHAKE_1,
                   sizeof(CMD_HANDSHAKE_1));  // Send first handshake packet, AC won't send a response
      delay(3);                               // Add small delay to mimic real wifi adapter
      send_command(CMD_HANDSHAKE_2,
                   sizeof(CMD_HANDSHAKE_2));  // Send second handshake packet, AC won't send a response
                                              // but we will trigger a resend

      this->state_ = ACState::Handshake;  // Update state to handshake started
    }
  } else if (this->state_ == ACState::FirstPoll &&
             millis() - this->last_packet_sent_ > FIRST_POLL_TIMEOUT)  // Handle sending first poll
  {
    ESP_LOGD(TAG, "Polling for the first time");
    send_command(CMD_POLL, sizeof(CMD_POLL));

    this->state_ = ACState::HandshakeEnding;
  } else if (this->state_ == ACState::HandshakeEnding &&
             millis() - this->last_packet_sent_ > INIT_END_TIMEOUT)  // Handle last handshake message
  {
    ESP_LOGD(TAG, "Finishing handshake [16/16]");
    send_command(CMD_HANDSHAKE_16, sizeof(CMD_HANDSHAKE_16));

    // State is set to ready in the response to this packet
  }
}

bool PanasonicACWLAN::verify_packet() {
  if (this->rx_buffer_.size() < 5)  // Drop packets that are too short
  {
    ESP_LOGW(TAG, "Dropping invalid packet (length)");
    this->rx_buffer_.clear();  // Reset buffer
    return false;
  }

  if (this->rx_buffer_[0] == 0x66)  // Sync packets are the only packet not starting with 0x5A
  {
    ESP_LOGI(TAG, "Received sync packet, triggering initialization");
    this->init_time_ -= INIT_TIMEOUT;  // Set init time back to trigger a initialization now
    this->rx_buffer_.clear();          // Reset buffer
    return false;
  }

  if (this->rx_buffer_[0] != HEADER)  // Check if header matches
  {
    ESP_LOGW(TAG, "Dropping invalid packet (header)");
    this->rx_buffer_.clear();  // Reset buffer
    return false;
  }

  if (this->state_ == ACState::Ready && this->waiting_for_response_)  // If we were waiting for a response, check if the
                                                                      // tx packet counter matches (if we are ready)
  {
    if (this->rx_buffer_[1] != this->transmit_packet_count_ - 1 &&
        this->rx_buffer_[1] != 0xFE)  // Check transmit packet counter
    {
      ESP_LOGW(TAG, "Correcting shifted tx counter");
      this->receive_packet_count_ = this->rx_buffer_[1];
    }
  } else if (this->state_ == ACState::Ready)  // If we were not waiting for a response, check if the rx packet counter
                                              // matches (if we are ready)
  {
    if (this->rx_buffer_[1] != this->receive_packet_count_)  // Check receive packet counter
    {
      ESP_LOGW(TAG, "Correcting shifted rx counter");
      this->receive_packet_count_ = this->rx_buffer_[1];
    }
  }

  uint8_t checksum = 0;  // Set checksum to first byte

  for (uint8_t i : this->rx_buffer_)  // Add all bytes together
    checksum += i;

  if (checksum != 0)  // Check if checksum is valid
  {
    ESP_LOGD(TAG, "Dropping invalid packet (checksum)");

    this->rx_buffer_.clear();  // Reset buffer
    return false;
  }

  return true;
}

/*
 * Field handling
 */

void PanasonicACWLAN::set_mode_value_(climate::ClimateMode mode) {
  switch (mode) {
    case climate::CLIMATE_MODE_COOL:
      set_value(0xB0, 0x42);
      set_value(0x80, 0x30);
      break;
    case climate::CLIMATE_MODE_HEAT:
      set_value(0xB0, 0x43);
      set_value(0x80, 0x30);
      break;
    case climate::CLIMATE_MODE_DRY:
      set_value(0xB0, 0x44);
      set_value(0x80, 0x30);
      break;
    case climate::CLIMATE_MODE_FAN_ONLY:
      set_value(0xB0, 0x45);
      set_value(0x80, 0x30);
      break;
    case climate::CLIMATE_MODE_HEAT_COOL:
    default:
      set_value(0xB0, 0x41);
      set_value(0x80, 0x30);
      break;
  }
}

climate::ClimateMode PanasonicACWLAN::determine_mode(uint8_t mode) {
  switch (mode)  // Check mode
  {
    case 0x41:  // Auto
      return climate::CLIMATE_MODE_HEAT_COOL;
    case 0x42:  // Cool
      return climate::CLIMATE_MODE_COOL;
    case 0x43:  // Heat
      return climate::CLIMATE_MODE_HEAT;
    case 0x44:  // Dry
      return climate::CLIMATE_MODE_DRY;
    case 0x45:  // Fan only?
      return climate::CLIMATE_MODE_FAN_ONLY;
    default:
      ESP_LOGW(TAG, "Received unknown climate mode");
      return climate::CLIMATE_MODE_OFF;
  }
}

climate::ClimateFanMode PanasonicACWLAN::determine_fan_speed(uint8_t speed) {
  switch (speed) {
    case 0x32:  // 1
      return climate::CLIMATE_FAN_LOW;
    case 0x33:  // 2
      return climate::CLIMATE_FAN_LOW;
    case 0x34:  // 3
      return climate::CLIMATE_FAN_MEDIUM;
    case 0x35:  // 4
      return climate::CLIMATE_FAN_HIGH;
    case 0x36:  // 5
      return climate::CLIMATE_FAN_HIGH;
    case 0x41:  // Auto
      return climate::CLIMATE_FAN_AUTO;
    default:
      ESP_LOGW(TAG, "Received unknown fan speed");
      return climate::CLIMATE_FAN_AUTO;
  }
}

climate::ClimatePreset PanasonicACWLAN::determine_preset(uint8_t preset) {
  switch (preset) {
    case 0x43:  // Quiet
      return climate::CLIMATE_PRESET_ECO;
    case 0x42:  // Powerful
      return climate::CLIMATE_PRESET_BOOST;
    case 0x41:  // Normal
      return climate::CLIMATE_PRESET_COMFORT;
    default:
      ESP_LOGW(TAG, "Received unknown preset");
      return climate::CLIMATE_PRESET_COMFORT;
  }
}

std::string PanasonicACWLAN::determine_swing_vertical(uint8_t swing) {
  switch (swing) {
    case 0x42:  // Down
      return "down";
    case 0x45:  // Down center
      return "down_center";
    case 0x43:  // Center
      return "center";
    case 0x44:  // Up Center
      return "up_center";
    case 0x41:  // Up
      return "up";
    default:
      ESP_LOGW(TAG, "Received unknown vertical swing position");
      return "Unknown";
  }
}

std::string PanasonicACWLAN::determine_swing_horizontal(uint8_t swing) {
  switch (swing) {
    case 0x42:  // Left
      return "left";
    case 0x5C:  // Left center
      return "left_center";
    case 0x43:  // Center
      return "center";
    case 0x56:  // Right center
      return "right_center";
    case 0x41:  // Right
      return "right";
    default:
      ESP_LOGW(TAG, "Received unknown horizontal swing position");
      return "Unknown";
  }
}

climate::ClimateSwingMode PanasonicACWLAN::determine_swing(uint8_t swing) {
  switch (swing) {
    case 0x41:  // Both
      return climate::CLIMATE_SWING_BOTH;
    case 0x42:  // Off
      return climate::CLIMATE_SWING_OFF;
    case 0x43:  // Vertical
      return climate::CLIMATE_SWING_VERTICAL;
    case 0x44:  // Horizontal
      return climate::CLIMATE_SWING_HORIZONTAL;
    default:
      ESP_LOGW(TAG, "Received unknown swing mode");
      return climate::CLIMATE_SWING_OFF;
  }
}

bool PanasonicACWLAN::determine_nanoex(uint8_t nanoex) {
  switch (nanoex) {
    case 0x42:
      return false;
    default:
      return true;
  }
}

/*
 * Packet handling
 */

void PanasonicACWLAN::handle_packet() {
  if (this->rx_buffer_[2] == 0x01 && this->rx_buffer_[3] == 0x01)  // Ping
  {
    ESP_LOGD(TAG, "Answering ping");
    send_command(CMD_PING, sizeof(CMD_PING), CommandType::Response);
  } else if (this->rx_buffer_[2] == 0x10 && this->rx_buffer_[3] == 0x89)  // Received query response
  {
    ESP_LOGD(TAG, "Received query response");

    // 125 bytes = standard poll; 129 bytes = poll with key 0x88 appended (see CMD_POLL_0x88).
    // The first poll after the handshake is always the standard one, so both sizes occur.
    if (this->rx_buffer_.size() != 125 && this->rx_buffer_.size() != 129) {
      ESP_LOGW(TAG, "Received invalid query response (size %u)", (unsigned) this->rx_buffer_.size());
      return;
    }

    // Capture the last known good mode while NOT in heat_8_15 mode, before this->mode is
    // overwritten below - covers the case where heat_8_15 is entered by some other
    // controller (app/remote) rather than through our own control().
    this->save_pre_heat_8_15_mode_();

    if (this->rx_buffer_[14] == 0x31)          // Check if power state is off
      this->mode = climate::CLIMATE_MODE_OFF;  // Climate is off
    else {
      this->mode = determine_mode(this->rx_buffer_[18]);  // Check mode if power state is not off
    }

    // Capture the last known good setpoint while NOT in heat_8_15 mode, before it's
    // overwritten below - covers the case where heat_8_15 is entered by some other
    // controller (app/remote) rather than through our own control().
    this->save_pre_heat_8_15_temperature_();

    update_target_temperature((int8_t) this->rx_buffer_[22]);
    update_current_temperature((int8_t) this->rx_buffer_[62]);
    update_outside_temperature((int8_t) this->rx_buffer_[66]);  // Set current (outside) temperature

    StringRef horizontalSwing(determine_swing_horizontal(this->rx_buffer_[34]));
    StringRef verticalSwing(determine_swing_vertical(this->rx_buffer_[38]));

    update_swing_horizontal(horizontalSwing);
    update_swing_vertical(verticalSwing);

    bool nanoex = determine_nanoex(this->rx_buffer_[50]);

    update_nanoex(nanoex);

    this->fan_mode = determine_fan_speed(this->rx_buffer_[26]);

    // Detect heat_8_15: HEAT + max fan (0x36 = level 5) + temp below normal minimum
    bool new_heat_8_15 = this->heat_8_15_preset_enabled_ &&
                         (this->rx_buffer_[14] != 0x31) &&
                         (this->rx_buffer_[18] == 0x43) &&
                         (this->rx_buffer_[26] == 0x36) &&
                         (this->rx_buffer_[22] < (uint8_t)(MIN_TEMPERATURE / TEMPERATURE_STEP));
    if (new_heat_8_15) {
      this->heat_8_15_mode_ = true;
      this->set_custom_preset_(PRESET_HEAT_8_15);
      this->preset = {};
    } else {
      if (this->heat_8_15_mode_) {
        this->heat_8_15_mode_ = false;
        this->clear_custom_preset_();
      }
      this->preset = determine_preset(this->rx_buffer_[42]);
    }

    this->swing_mode = determine_swing(this->rx_buffer_[30]);

    // Error/status code: 4 ASCII chars starting at byte 84 in the query response
    // (e.g. "H000" = no fault, "H990" = comm/fault latched). The AC reports this in
    // every poll, so it is a fully passive fault beacon — no command needed.
    std::string error_code;
    for (int i = 84; i <= 87 && i < (int) this->rx_buffer_.size(); i++) {
      uint8_t b = this->rx_buffer_[i];
      if (b >= 0x20 && b < 0x7F)
        error_code += (char) b;
    }
    update_error_code(error_code);

    // Key 0x88: "00 88 01 VV" at bytes 124-127, after the 0x86 block and before the checksum.
    if (this->rx_buffer_.size() == 129 && this->rx_buffer_[125] == 0x88 && this->rx_buffer_[126] == 0x01)
      update_key_0x88(this->rx_buffer_[127]);

    // climate::ClimateAction action = determine_action(); // Determine the current action of the AC
    // this->action = action;

    this->publish_state();
  } else if (this->rx_buffer_[2] == 0x10 && this->rx_buffer_[3] == 0x88)  // Command ack
  {
    ESP_LOGV(TAG, "Received command ack");
  } else if (this->rx_buffer_[2] == 0x10 && this->rx_buffer_[3] == 0x0A)  // Report
  {
    ESP_LOGV(TAG, "Received report");
    send_command(CMD_REPORT_ACK, sizeof(CMD_REPORT_ACK), CommandType::Response);

    if (this->rx_buffer_.size() < 13) {
      ESP_LOGE(TAG, "Report is too short to handle");
      return;
    }

    // 0 = Header & packet type
    // 1 = Packet length
    // 2 = Key value pair counter
    for (int i = 0; i < this->rx_buffer_[10]; i++) {
      // Offset everything by header, packet length and pair counter (4 * 3)
      // then offset by pair length (i * 4)
      int currentIndex = (4 * 3) + (i * 4);

      // 0 = Header
      // 1 = Data
      // 2 = Data
      // 3 = ?
      switch (this->rx_buffer_[currentIndex]) {
        case 0x80:  // Power mode
          switch (this->rx_buffer_[currentIndex + 2]) {
            case 0x30:  // Power mode on
              ESP_LOGV(TAG, "Received power mode on");
              // Ignore power on and let mode be set by other report
              break;
            case 0x31:  // Power mode off
              ESP_LOGV(TAG, "Received power mode off");
              this->mode = climate::CLIMATE_MODE_OFF;
              if (this->heat_8_15_mode_) {
                this->heat_8_15_mode_ = false;
                this->clear_custom_preset_();
              }
              break;
            default:
              ESP_LOGW(TAG, "Received unknown power mode");
              break;
          }
          break;
        case 0xB0:  // Mode
          this->mode = determine_mode(this->rx_buffer_[currentIndex + 2]);
          if (this->heat_8_15_mode_ && this->mode != climate::CLIMATE_MODE_HEAT) {
            this->heat_8_15_mode_ = false;
            this->clear_custom_preset_();
          }
          break;
        case 0x31:  // Target temperature
          ESP_LOGV(TAG, "Received target temperature");
          update_target_temperature((int8_t) this->rx_buffer_[currentIndex + 2]);
          break;
        case 0xA0:  // Fan speed
          ESP_LOGV(TAG, "Received fan speed");
          this->fan_mode = determine_fan_speed(this->rx_buffer_[currentIndex + 2]);
          if (this->heat_8_15_mode_ && this->rx_buffer_[currentIndex + 2] != 0x36) {
            this->heat_8_15_mode_ = false;
            this->clear_custom_preset_();
          }
          break;
        case 0xB2: // Preset
          ESP_LOGV(TAG, "Received preset");
          this->preset = determine_preset(this->rx_buffer_[currentIndex + 2]);
          break;
        case 0xA1:
          ESP_LOGV(TAG, "Received swing mode");
          this->swing_mode = determine_swing(this->rx_buffer_[currentIndex + 2]);
          break;
        case 0xA5:  // Horizontal swing position
          ESP_LOGV(TAG, "Received horizontal swing position");

          update_swing_horizontal(StringRef(determine_swing_horizontal(this->rx_buffer_[currentIndex + 2])));
          break;
        case 0xA4:  // Vertical swing position
          ESP_LOGV(TAG, "Received vertical swing position");

          update_swing_vertical(StringRef(determine_swing_vertical(this->rx_buffer_[currentIndex + 2])));
          break;
        case 0x33:  // nanoex mode
          ESP_LOGV(TAG, "Received nanoex state");

          update_nanoex(determine_nanoex(this->rx_buffer_[currentIndex + 2]));
          break;
        case 0x20:
          ESP_LOGV(TAG, "Received unknown nanoex field");
          // Not sure what this one, ignore it for now
          break;
        default:
          ESP_LOGW(TAG, "Report has unknown field");
          break;
      }
    }

    climate::ClimateAction action = determine_action();  // Determine the current action of the AC
    this->action = action;

    this->publish_state();
  } else if (this->rx_buffer_[2] == 0x01 && this->rx_buffer_[3] == 0x80)  // Answer for handshake 16
  {
    ESP_LOGI(TAG, "Panasonic AC component v%s initialized", VERSION);
    this->state_ = ACState::Ready;
  } else {
    ESP_LOGW(TAG, "Received unknown packet");
  }
}

void PanasonicACWLAN::handle_handshake_packet() {
  if (this->rx_buffer_[2] == 0x00 && this->rx_buffer_[3] == 0x89)  // Answer for handshake 2
  {
    ESP_LOGD(TAG, "Answering handshake [2/16]");
    send_command(CMD_HANDSHAKE_3, sizeof(CMD_HANDSHAKE_3));
  } else if (this->rx_buffer_[2] == 0x00 && this->rx_buffer_[3] == 0x8C)  // Answer for handshake 3
  {
    ESP_LOGD(TAG, "Answering handshake [3/16]");
    send_command(CMD_HANDSHAKE_4, sizeof(CMD_HANDSHAKE_4));
  } else if (this->rx_buffer_[2] == 0x00 && this->rx_buffer_[3] == 0x90)  // Answer for handshake 4
  {
    ESP_LOGD(TAG, "Answering handshake [4/16]");
    send_command(CMD_HANDSHAKE_5, sizeof(CMD_HANDSHAKE_5));
  } else if (this->rx_buffer_[2] == 0x00 && this->rx_buffer_[3] == 0x91)  // Answer for handshake 5
  {
    ESP_LOGD(TAG, "Answering handshake [5/16]");
    send_command(CMD_HANDSHAKE_6, sizeof(CMD_HANDSHAKE_6));
  } else if (this->rx_buffer_[2] == 0x00 && this->rx_buffer_[3] == 0x92)  // Answer for handshake 6
  {
    ESP_LOGD(TAG, "Answering handshake [6/16]");
    send_command(CMD_HANDSHAKE_7, sizeof(CMD_HANDSHAKE_7));
  } else if (this->rx_buffer_[2] == 0x00 && this->rx_buffer_[3] == 0xC1)  // Answer for handshake 7
  {
    ESP_LOGD(TAG, "Answering handshake [7/16]");
    send_command(CMD_HANDSHAKE_8, sizeof(CMD_HANDSHAKE_8));
  } else if (this->rx_buffer_[2] == 0x01 && this->rx_buffer_[3] == 0xCC)  // Answer for handshake 8
  {
    ESP_LOGD(TAG, "Answering handshake [8/16]");
    send_command(CMD_HANDSHAKE_9, sizeof(CMD_HANDSHAKE_9));
  } else if (this->rx_buffer_[2] == 0x10 && this->rx_buffer_[3] == 0x80)  // Answer for handshake 9
  {
    ESP_LOGD(TAG, "Answering handshake [9/16]");
    send_command(CMD_HANDSHAKE_10, sizeof(CMD_HANDSHAKE_10));
  } else if (this->rx_buffer_[2] == 0x10 && this->rx_buffer_[3] == 0x81)  // Answer for handshake 10
  {
    ESP_LOGD(TAG, "Answering handshake [10/16]");
    send_command(CMD_HANDSHAKE_11, sizeof(CMD_HANDSHAKE_11));
  } else if (this->rx_buffer_[2] == 0x00 && this->rx_buffer_[3] == 0x98)  // Answer for handshake 11
  {
    ESP_LOGD(TAG, "Answering handshake [11/16]");
    send_command(CMD_HANDSHAKE_12, sizeof(CMD_HANDSHAKE_12));
  } else if (this->rx_buffer_[2] == 0x01 && this->rx_buffer_[3] == 0x80)  // Answer for handshake 12
  {
    ESP_LOGD(TAG, "Answering handshake [12/16]");
    send_command(CMD_HANDSHAKE_13, sizeof(CMD_HANDSHAKE_13));
  } else if (this->rx_buffer_[2] == 0x10 && this->rx_buffer_[3] == 0x88)  // Answer for handshake 13
  {
    // Ignore
    ESP_LOGD(TAG, "Ignoring handshake [13/16]");
  } else if (this->rx_buffer_[2] == 0x01 &&
             this->rx_buffer_[3] == 0x09)  // First unsolicited packet from AC containing rx counter
  {
    ESP_LOGD(TAG, "Received rx counter [14/16]");
    this->receive_packet_count_ = this->rx_buffer_[1];  // Set rx packet counter
    send_command(CMD_HANDSHAKE_14, sizeof(CMD_HANDSHAKE_14), CommandType::Response);
  } else if (this->rx_buffer_[2] == 0x00 && this->rx_buffer_[3] == 0x20)  // Second unsolicited packet from AC
  {
    ESP_LOGD(TAG, "Answering handshake [15/16]");
    this->state_ = ACState::FirstPoll;  // Start delayed first poll
    send_command(CMD_HANDSHAKE_15, sizeof(CMD_HANDSHAKE_15), CommandType::Response);
  } else {
    ESP_LOGW(TAG, "Received unknown packet during initialization");
  }
}

/*
 * Packet sending
 */

void PanasonicACWLAN::send_set_command() {
  // Size of packet is 3 * 4 (for the header, packet size, and key value pair counter)
  // setQueueIndex * 4 for the individual key value pairs
  int packetLength = (3 * 4) + (this->set_queue_index_ * 4);
  std::vector<uint8_t> packet(packetLength);

  // Mark this packet as a set command
  packet[2] = 0x10;
  packet[3] = 0x08;

  packet[4] = 0x00;                                  // Packet size header
  packet[5] = (4 * this->set_queue_index_) - 1 + 6;  // Packet size, key value pairs * 4, subtract checksum (-1), add 4
                                                     // for key value pair counter and 2 for rest of packet size
  packet[6] = 0x01;
  packet[7] = 0x01;

  packet[8] = 0x30;  // Key value pair counter header
  packet[9] = 0x01;
  packet[10] = this->set_queue_index_;  // Key value pair counter
  packet[11] = 0x00;

  for (int i = 0; i < this->set_queue_index_; i++) {
    packet[12 + (i * 4) + 0] = this->set_queue_[i][0];  // Key
    packet[12 + (i * 4) + 1] = 0x01;                    // Unknown, always 0x01
    packet[12 + (i * 4) + 2] = this->set_queue_[i][1];  // Value
    packet[12 + (i * 4) + 3] =
        0x00;  // Unknown, either 0x00 or 0x01 or 0x02; overwritten by checksum on last key value pair
  }

  send_packet(packet, CommandType::Normal);
  this->set_queue_index_ = 0;
}

void PanasonicACWLAN::send_command(const uint8_t *command, size_t commandLength, CommandType type) {
  std::vector<uint8_t> packet(commandLength + 3);  // Reserve space for upcoming packet

  for (int i = 0; i < commandLength; i++)  // Loop through command
  {
    packet[i + 2] = command[i];  // Add to packet
  }

  this->last_command_ = command;               // Store the last command we sent
  this->last_command_length_ = commandLength;  // Store the length of the last command we sent

  send_packet(packet, type);  // Actually send the constructed packet
}

void PanasonicACWLAN::send_packet(std::vector<uint8_t> packet, CommandType type) {
  uint8_t length = packet.size();

  uint8_t checksum = 0;  // Checksum is calculated by adding all bytes together
  packet[0] = HEADER;    // Write header to packet

  uint8_t packetCount = this->transmit_packet_count_;  // Set packet counter

  if (type == CommandType::Response)
    packetCount = this->receive_packet_count_;  // Set the packet counter to the rx counter
  else if (type == CommandType::Resend)
    packetCount = this->transmit_packet_count_ -
                  1;  // Set the packet counter to the tx counter -1 (we are sending the same packet again)

  packet[1] = packetCount;  // Write to packet

  for (uint8_t i : packet)  // Loop through payload to calculate checksum
  {
    checksum += i;  // Add byte to checksum
  }

  checksum = (~checksum + 1);     // Compute checksum
  packet[length - 1] = checksum;  // Add checksum to end of packet

  this->last_packet_sent_ = millis();  // Save the time when we sent the last packet

  if (type == CommandType::Normal)  // Do not increase tx counter if this was a response or if this was a resent packet
  {
    if (this->transmit_packet_count_ == 0xFE)
      this->transmit_packet_count_ = 0x01;  // Special case, roll over transmit counter after 0xFE
    else
      this->transmit_packet_count_++;  // Increase tx packet counter if this wasn't a response
  } else if (type == CommandType::Response) {
    if (this->receive_packet_count_ == 0xFE)
      this->receive_packet_count_ = 0x01;  // Special case, roll over receive counter after 0xFE
    else
      this->receive_packet_count_++;  // Increase rx counter if this was a response
  }

  if (type != CommandType::Response)     // Don't wait for a response for responses
    this->waiting_for_response_ = true;  // Mark that we are waiting for a response

  write_array(packet);       // Write to UART
  log_packet(packet, true);  // Write to log
}

/*
 * Helpers
 */
void PanasonicACWLAN::handle_resend() {
  if (this->waiting_for_response_ && millis() - this->last_packet_sent_ > RESPONSE_TIMEOUT &&
      this->rx_buffer_.empty())  // Check if AC failed to respond in time and resend packet, if nothing was received yet
  {
    ESP_LOGD(TAG, "Resending previous packet");
    send_command(this->last_command_, this->last_command_length_, CommandType::Resend);
  }
}

void PanasonicACWLAN::set_value(uint8_t key, uint8_t value) {
  if (this->set_queue_index_ >= 15) {
    ESP_LOGE(TAG, "Set queue overflow");
    this->set_queue_index_ = 0;
    return;
  }

  this->set_queue_[this->set_queue_index_][0] = key;
  this->set_queue_[this->set_queue_index_][1] = value;
  this->set_queue_index_++;
}

/*
 * Sensor handling
 */

void PanasonicACWLAN::on_vertical_swing_change(const StringRef& swing) {
  if (this->state_ != ACState::Ready)
    return;

  ESP_LOGD(TAG, "Setting vertical swing position");

  if (swing == "down")
    set_value(0xA4, 0x42);
  else if (swing == "down_center")
    set_value(0xA4, 0x45);
  else if (swing == "center")
    set_value(0xA4, 0x43);
  else if (swing == "up_center")
    set_value(0xA4, 0x44);
  else if (swing == "up")
    set_value(0xA4, 0x41);

  send_set_command();
}

void PanasonicACWLAN::on_horizontal_swing_change(const StringRef &swing) {
  if (this->state_ != ACState::Ready)
    return;

  ESP_LOGD(TAG, "Setting horizontal swing position");

  if (swing == "left")
    set_value(0xA5, 0x42);
  else if (swing == "left_center")
    set_value(0xA5, 0x5C);
  else if (swing == "center")
    set_value(0xA5, 0x43);
  else if (swing == "right_center")
    set_value(0xA5, 0x56);
  else if (swing == "right")
    set_value(0xA5, 0x41);

  send_set_command();
}

void PanasonicACWLAN::on_nanoex_change(bool state) {
  if (this->state_ != ACState::Ready)
    return;

  if (state) {
    ESP_LOGV(TAG, "Turning nanoex on");
    set_value(0x33, 0x45);  // nanoeX on
  } else {
    ESP_LOGV(TAG, "Turning nanoex off");
    set_value(0x33, 0x42);  // nanoeX off
  }

  send_set_command();
}

void PanasonicACWLAN::on_eco_change(bool state) {
  if (this->state_ != ACState::Ready)
    return;

  return;

  // TODO: implement eco

  // if (state) {
  //   ESP_LOGV(TAG, "Turning eco on");
  //   set_value(..., ...);  // eco on
  // } else {
  //   ESP_LOGV(TAG, "Turning eco off");
  //   set_value(..., ...);  // eco off
  // }

  // send_set_command();
}

void PanasonicACWLAN::on_econavi_change(bool state) {
  if (this->state_ != ACState::Ready)
    return;

  return;

  // TODO: implement econavi

  // if (state) {
  //   ESP_LOGV(TAG, "Turning econavi on");
  //   set_value(..., ...);  // econavi on
  // } else {
  //   ESP_LOGV(TAG, "Turning econavi off");
  //   set_value(..., ...);  // econavi off
  // }

  // send_set_command();
}

void PanasonicACWLAN::on_mild_dry_change(bool state) {
  if (this->state_ != ACState::Ready)
    return;

  return;

  // TODO: implement mild_dry

  // if (state) {
  //   ESP_LOGV(TAG, "Turning mild_dry on");
  //   set_value(..., ...);  // mild_dry on
  // } else {
  //   ESP_LOGV(TAG, "Turning mild_dry off");
  //   set_value(..., ...);  // mild_dry off
  // }

  // send_set_command();
}

// Publishes key 0x88 as two hex digits ("42"), only when the value changes.
void PanasonicACWLAN::update_key_0x88(uint8_t val) {
  if (this->key_0x88_text_sensor_ == nullptr)
    return;
  char buf[3];
  snprintf(buf, sizeof(buf), "%02X", val);
  if (this->key_0x88_state_ == buf)
    return;
  this->key_0x88_state_ = buf;
  ESP_LOGD(TAG, "Key 0x88 changed to %s", buf);
  this->key_0x88_text_sensor_->publish_state(this->key_0x88_state_);
}

}  // namespace WLAN
}  // namespace panasonic_ac
}  // namespace esphome
