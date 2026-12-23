// A read that finished just before its device was closed: the close clears its device handle, and handling it afterwards
// read through that null handle (the GameCube adapter's reconnect crash, 1.0.67 to 1.1.5). It is dropped instead.
#include <config.h>
#include "libusbi.h"
#include <stdio.h>

static int called = 0;
static void LIBUSB_CALL finished(struct libusb_transfer* t) { (void)t; ++called; }

int main(void) {
  libusb_context* ctx = NULL;
  if (libusb_init(&ctx) != 0) { puts("libusb_init failed"); return 1; }
  struct libusb_device* dev = usbi_alloc_device(ctx, 0x7001);
  struct libusb_transfer* transfer = libusb_alloc_transfer(0);
  if (!dev || !transfer) { puts("out of memory"); return 1; }
  struct usbi_transfer* itransfer = LIBUSB_TRANSFER_TO_USBI_TRANSFER(transfer);
  unsigned char buffer[37];
  libusb_fill_interrupt_transfer(transfer, NULL, 0x81, buffer, sizeof buffer, finished, NULL, 0);
  itransfer->dev = dev;            // as libusb_submit_transfer leaves it
  transfer->dev_handle = NULL;     // as do_close leaves it
  usbi_signal_transfer_completion(itransfer);
  struct timeval none = {0, 0};
  const int rc = libusb_handle_events_timeout_completed(ctx, &none, NULL);
  if (rc != 0 || called != 0) { printf("rc %d, callback ran %d times\n", rc, called); return 1; }
  puts("a finished read of a closed device is dropped");
  return 0;
}
