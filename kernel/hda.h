#ifndef AETHER_KERNEL_HDA_H
#define AETHER_KERNEL_HDA_H

#include <stdbool.h>
#include <stdint.h>

/* Initialize one PCI High Definition Audio controller and discover codec 0..15. */
bool aether_hda_init(void);
bool aether_hda_present(void);
uint8_t aether_hda_codec_address(void);
uint32_t aether_hda_codec_id(void);
uint16_t aether_hda_audio_function_group_count(void);
uint16_t aether_hda_widget_count(void);
uint16_t aether_hda_output_converter_count(void);
uint16_t aether_hda_pin_complex_count(void);
bool aether_hda_output_path_found(void);
bool aether_hda_output_route_programmed(void);
bool aether_hda_converter_format_configured(void);
uint16_t aether_hda_converter_format(void);
uint8_t aether_hda_output_pin_node(void);
uint8_t aether_hda_output_dac_node(void);
uint8_t aether_hda_output_path_length(void);
bool aether_hda_output_pin_enabled(void);
const char *aether_hda_error(void);

#endif
