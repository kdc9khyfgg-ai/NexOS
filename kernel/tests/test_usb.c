#include <stdio.h>
#include <string.h>
#include "../src/usb/usb.h"

/* Windows-host test shim: panic=abort means this is never called. */
void rust_eh_personality(void) {}

static const uint8_t config[] = {
  9,2,50,0,2,1,0,0x80,50,
  9,4,0,0,1,3,1,2,0, 7,5,0x81,3,8,0,10,
  9,4,0,1,0,3,1,2,0, 9,4,1,0,1,8,6,0x50,0,
  7,5,0x02,2,64,0,0
};
static const uint8_t duplicate_endpoint_config[] = {
  9,2,32,0,1,1,0,0x80,50,
  9,4,0,0,2,3,1,2,0,
  7,5,0x81,3,8,0,10,
  7,5,0x81,3,8,0,10
};
int main(void) {
  struct usb_configuration_info info;
  if (!usb_parse_configuration(config,sizeof(config),&info) || info.interface_count!=2 || info.endpoint_count!=2 || info.interfaces[1].alternate_setting!=1) return 1;
  uint8_t bad[sizeof(config)]; memcpy(bad,config,sizeof(bad)); bad[2]=40;
  if (usb_parse_configuration(bad,sizeof(bad),&info)) return 2;
  if (usb_parse_configuration(duplicate_endpoint_config,
                             sizeof(duplicate_endpoint_config), &info)) return 3;
  if (usb_parse_configuration(config, SIZE_MAX, &info)) return 4;
  uint8_t malformed_endpoint[sizeof(duplicate_endpoint_config)];
  memcpy(malformed_endpoint, duplicate_endpoint_config,
         sizeof(malformed_endpoint));
  malformed_endpoint[21] = 0x80; /* reserved bmAttributes bits */
  if (usb_parse_configuration(malformed_endpoint,
                              sizeof(malformed_endpoint), &info)) return 5;
  puts("USB Rust ABI tests passed"); return 0;
}

