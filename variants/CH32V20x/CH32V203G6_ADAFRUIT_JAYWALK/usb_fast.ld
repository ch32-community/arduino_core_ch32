/* TinyUF2 and the application share the first 32 KiB of zero-wait flash.
 * Place the USB IRQ, queue and control transfers before ordinary sketch code
 * so back-to-back EP0 requests do not overrun the CH32 handshake workaround.
 * Keep the NeoPixel timing loop in the same region when it is linked. */
.text : {
  *(.text)
  *(.text.USB_LP_CAN1_RX0_IRQHandler .text.USB_HP_CAN1_TX_IRQHandler)
  *(.text.dcd_int_* .text.dcd_event_handler .text.tud_event_hook_cb)
  *(.text.NVIC_EnableIRQ* .text.NVIC_DisableIRQ* .text.usbd_int_set*)
  *(.text.tu_hwfifo_* .text.tu_fifo_*_access_mode* .text.advance_index* .text.ff_peek_local*)
  *(.text.btable_set_rx_bufsize* .text.pma_align_buffer_size*)
  *(.text.dcd_edpt_xfer* .text.edpt_xfer* .text.dcd_transmit_packet*)
  *(.text.usbd_edpt_xfer* .text.tud_control_* .text.data_stage_xact*)
  *(.text._ZN17Adafruit_NeoPixel4showEv*)
  *(.text.tud_task_ext*)
  *(.text.*dap_swd_transfer_word* .text.*dap_transferPhS* .text.*dap_transfer_block* .text.*dap_parity*)
  *(.text.*DAP_CONFIG_SW* .text.*DAP_CONFIG_CH32_mode*)
  *(.text.*dap_process_request* .text.*dap_host_request* .text.*dap_host_jtag_request*)
  *(.text.*Adafruit_USBD_CMSISDAP4taskEv* .text.dapd_xfer_cb* .text.dap_usb_*)
  *(.text.usbd_edpt_claim* .text.usbd_edpt_release* .text.usbd_edpt_busy* .text.usbd_app_driver_get_cb*)
}
