#include <algorithm>
#include <arpa/inet.h>
#include <errno.h>
#include <ifaddrs.h>
#include <fcntl.h>
#include <linux/uinput.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <time.h>
#include <string.h>
#include <net/if.h>
#include <netdb.h>
#include <netinet/in.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>

#include <iostream>

struct NETPADData {
  uint16_t buttons;
  int8_t stickX;
  int8_t stickY;
  int8_t substickX;
  int8_t substickY;
  uint8_t triggerL;
  uint8_t triggerR;
} paddata;

enum {
  A = 0x0001,
  B = 0x0002,
  X = 0x0004,
  Y = 0x0008,
  START = 0x0010,
  D_LEFT = 0x0100,
  D_RIGHT = 0x0200,
  D_DOWN = 0x0400,
  D_UP = 0x0800,
  Z = 0x1000,
  TRIG_R = 0x2000,
  TRIG_L = 0x4000
} btn_values;

#define PAYLOAD "\x09\xAD\x09\xAD"

#define IP_ADDR "192.168.1.115"
#define PORT "2477"

const int MAX_EFFECTS = 16;

struct Effect {
  uint8_t strength; // 0 to 255
  int length;      // ms, 0 = until stopped
  int64_t until;   // -1 = until stopped, 0 = not playing
} effects[MAX_EFFECTS];

int64_t now_ms() {
  timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return t.tv_sec * 1000LL + t.tv_nsec / 1000000;
}

void emit(int fd, int type, int code, int value) {
  input_event ev = {};
  ev.type = type;
  ev.code = code;
  ev.value = value;
  if (write(fd, &ev, sizeof(ev)) != sizeof(ev)) perror("write uinput");
}

void setup_axis(int fd, int code, int min, int max, int flat) {
  uinput_abs_setup abs = {};
  abs.code = code;
  abs.absinfo.minimum = min;
  abs.absinfo.maximum = max;
  abs.absinfo.flat = flat;
  ioctl(fd, UI_SET_ABSBIT, code);
  ioctl(fd, UI_ABS_SETUP, &abs);
}

void handle_ff(int fd) {
  input_event ev;
  while (read(fd, &ev, sizeof(ev)) == sizeof(ev)) {
    if (ev.type == EV_UINPUT && ev.code == UI_FF_UPLOAD) {
      uinput_ff_upload up = {};
      up.request_id = ev.value;
      if (ioctl(fd, UI_BEGIN_FF_UPLOAD, &up) < 0) continue;
      int id = up.effect.id;
      if (id >= 0 && id < MAX_EFFECTS) {
        int mag = std::max(up.effect.u.rumble.strong_magnitude,
                           up.effect.u.rumble.weak_magnitude);
        // 0..65535 -> 0..255, rounding up so weak effects are not lost
        effects[id].strength = (mag + 256) / 257;
        effects[id].length = up.effect.replay.length;
      }
      up.retval = 0;
      ioctl(fd, UI_END_FF_UPLOAD, &up);
    } else if (ev.type == EV_UINPUT && ev.code == UI_FF_ERASE) {
      uinput_ff_erase er = {};
      er.request_id = ev.value;
      if (ioctl(fd, UI_BEGIN_FF_ERASE, &er) < 0) continue;
      if (er.effect_id < MAX_EFFECTS) effects[er.effect_id] = {};
      er.retval = 0;
      ioctl(fd, UI_END_FF_ERASE, &er);
    } else if (ev.type == EV_FF && ev.code < MAX_EFFECTS) {
      Effect& e = effects[ev.code];
      if (ev.value <= 0)
        e.until = 0;
      else
        e.until = e.length ? now_ms() + (int64_t)e.length * ev.value : -1;
    }
  }
}

uint8_t rumble_strength() {
  int64_t now = now_ms();
  uint8_t best = 0;
  for (const Effect& e : effects)
    if (e.until == -1 || e.until > now) best = std::max(best, e.strength);
  return best;
}

int resolve_helper(const char* hostname, int family, const char* service,
                   sockaddr_storage* pAddr) {
  int result;
  addrinfo* result_list = NULL;
  addrinfo hints = {};
  hints.ai_family = family;
  hints.ai_socktype = SOCK_DGRAM;
  result = getaddrinfo(hostname, service, &hints, &result_list);
  if (result == 0) {
    memcpy(pAddr, result_list->ai_addr, result_list->ai_addrlen);
    freeaddrinfo(result_list);
  }

  return result;
}

int main(int argc, char* argv[]) {
  int result = 0;
  int fd;
  int rc = 1;
  int sock = socket(AF_INET, SOCK_DGRAM, 0);

  int ui = open("/dev/uinput", O_RDWR | O_NONBLOCK);
  if (ui < 0) {
    perror("open /dev/uinput");
    exit(1);
  }

  ioctl(ui, UI_SET_EVBIT, EV_ABS);
  setup_axis(ui, ABS_X, -100, 100, 10);
  setup_axis(ui, ABS_Y, -100, 100, 10);
  setup_axis(ui, ABS_RX, -100, 100, 10);
  setup_axis(ui, ABS_RY, -100, 100, 10);
  setup_axis(ui, ABS_RZ, 0, 210, 0);
  setup_axis(ui, ABS_Z, 0, 210, 0);

  ioctl(ui, UI_SET_EVBIT, EV_KEY);
  for (int key : {BTN_SOUTH, BTN_EAST, BTN_NORTH, BTN_WEST, BTN_Z, BTN_TL,
                  BTN_TR, BTN_START, BTN_DPAD_UP, BTN_DPAD_DOWN,
                  BTN_DPAD_LEFT, BTN_DPAD_RIGHT})
    ioctl(ui, UI_SET_KEYBIT, key);

  ioctl(ui, UI_SET_EVBIT, EV_FF);
  ioctl(ui, UI_SET_FFBIT, FF_RUMBLE);

  uinput_setup setup = {};
  strcpy(setup.name, "Nintendo GameCube Controller");
  setup.ff_effects_max = MAX_EFFECTS;
  if (ioctl(ui, UI_DEV_SETUP, &setup) < 0 || ioctl(ui, UI_DEV_CREATE) < 0) {
    perror("create uinput device");
    exit(1);
  }

  sockaddr_in addrListen = {};
  addrListen.sin_family = AF_INET;
  result = bind(sock, (sockaddr*)&addrListen, sizeof(addrListen));
  if (result == -1) {
    int lasterror = errno;
    std::cout << "error: " << lasterror;
    exit(1);
  }

  sockaddr_storage addrDest = {};
  result = resolve_helper(argc > 1 ? argv[1] : IP_ADDR, AF_INET, PORT, &addrDest);
  if (result != 0) {
    int lasterror = errno;
    std::cout << "error: " << lasterror;
    exit(1);
  }

  result = sendto(sock, PAYLOAD, 4, 0, (sockaddr*)&addrDest, sizeof(addrDest));
  if (result != 4) {
    int lasterror = errno;
    std::cout << "error: " << lasterror;
    exit(1);
  }

  std::cout << result << " bytes sent" << std::endl;

  uint8_t motor = 0;
  int64_t lastSent = 0;

  while (true) {
    pollfd fds[2] = {{sock, POLLIN, 0}, {ui, POLLIN, 0}};
    if (poll(fds, 2, 20) < 0) {
      perror("poll");
      exit(1);
    }

    if (fds[1].revents & POLLIN) handle_ff(ui);

    // send on every change, and repeat while on so the Wii does not time out
    uint8_t want = rumble_strength();
    if (want != motor || (want && now_ms() - lastSent >= 100)) {
      sendto(sock, &want, 1, 0, (sockaddr*)&addrDest, sizeof(sockaddr_in));
      motor = want;
      lastSent = now_ms();
    }

    if (!(fds[0].revents & POLLIN)) continue;
    result = recv(sock, &paddata, 8, 0);
    if (result == -1) {
      int lasterror = errno;
      std::cout << "error: " << lasterror;
      exit(1);
    }

    emit(ui, EV_ABS, ABS_X, paddata.stickX);
    emit(ui, EV_ABS, ABS_Y, -paddata.stickY);
    emit(ui, EV_ABS, ABS_RX, paddata.substickX);
    emit(ui, EV_ABS, ABS_RY, -paddata.substickY);
    emit(ui, EV_ABS, ABS_RZ, paddata.triggerR);
    emit(ui, EV_ABS, ABS_Z, paddata.triggerL);

    emit(ui, EV_KEY, BTN_SOUTH,
                                (paddata.buttons & A) == A ? 1 : 0);
    emit(ui, EV_KEY, BTN_EAST,
                                (paddata.buttons & X) == X ? 1 : 0);
    emit(ui, EV_KEY, BTN_NORTH,
                                (paddata.buttons & Y) == Y ? 1 : 0);
    emit(ui, EV_KEY, BTN_WEST,
                                (paddata.buttons & B) == B ? 1 : 0);
    emit(ui, EV_KEY, BTN_Z,
                                (paddata.buttons & Z) == Z ? 1 : 0);
    emit(ui, EV_KEY, BTN_TL,
                                (paddata.buttons & TRIG_L) == TRIG_L ? 1 : 0);
    emit(ui, EV_KEY, BTN_TR,
                                (paddata.buttons & TRIG_R) == TRIG_R ? 1 : 0);
    emit(ui, EV_KEY, BTN_START,
                                (paddata.buttons & START) == START ? 1 : 0);
    emit(ui, EV_KEY, BTN_DPAD_UP,
                                (paddata.buttons & D_UP) == D_UP ? 1 : 0);
    emit(ui, EV_KEY, BTN_DPAD_DOWN,
                                (paddata.buttons & D_DOWN) == D_DOWN ? 1 : 0);
    emit(ui, EV_KEY, BTN_DPAD_LEFT,
                                (paddata.buttons & D_LEFT) == D_LEFT ? 1 : 0);
    emit(ui, EV_KEY, BTN_DPAD_RIGHT,
                                (paddata.buttons & D_RIGHT) == D_RIGHT ? 1 : 0);

    emit(ui, EV_SYN, SYN_REPORT, 0);
  }

  return 0;
}
