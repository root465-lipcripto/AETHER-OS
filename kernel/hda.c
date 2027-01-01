#include "hda.h"
#include "lapic.h"
#include "pci.h"
#include "vm.h"

#define HDA_DEVICE_CLASS 0x04u
#define HDA_DEVICE_SUBCLASS 0x03u
#define HDA_GCAP 0x00u
#define HDA_GCTL 0x08u
#define HDA_STATESTS 0x0eu
#define HDA_CORBLBASE 0x40u
#define HDA_CORBUBASE 0x44u
#define HDA_CORBWP 0x48u
#define HDA_CORBRP 0x4au
#define HDA_CORBCTL 0x4cu
#define HDA_CORBSIZE 0x4eu
#define HDA_RIRBLBASE 0x50u
#define HDA_RIRBUBASE 0x54u
#define HDA_RIRBWP 0x58u
#define HDA_RINTCNT 0x5au
#define HDA_RIRBCTL 0x5cu
#define HDA_RIRBSTS 0x5du
#define HDA_OUTPUT_STREAMS 0x80u
#define HDA_STREAM_STRIDE 0x20u
#define HDA_RING_COUNT 256u
#define HDA_POLL_LIMIT 1000000u
#define HDA_TEST_FRAMES 8192u
#define HDA_TEST_PCM_BYTES (HDA_TEST_FRAMES*4u)
#define HDA_STREAM_RUN (1u<<1)
#define HDA_STREAM_RESET (1u<<0)
#define HDA_STREAM_FIFO_READY (1u<<5)
#define HDA_STREAM_TAG_ONE (1u<<4)
#define HDA_PARAMETER 0x0f00u
#define HDA_PARAM_SUBORDINATE_NODES 0x04u
#define HDA_PARAM_FUNCTION_GROUP_TYPE 0x05u
#define HDA_PARAM_WIDGET_CAPABILITIES 0x09u
#define HDA_PARAM_PIN_CAPABILITIES 0x0cu
#define HDA_PARAM_CONNECTION_LIST 0x0eu
#define HDA_PARAM_SUPPORTED_PCM 0x0au
#define HDA_PARAM_SUPPORTED_FORMATS 0x0bu
#define HDA_FUNCTION_GROUP_AUDIO 0x01u
#define HDA_WIDGET_AUDIO_OUTPUT 0x00u
#define HDA_WIDGET_AUDIO_INPUT 0x01u
#define HDA_WIDGET_MIXER 0x02u
#define HDA_WIDGET_SELECTOR 0x03u
#define HDA_WIDGET_PIN_COMPLEX 0x04u
#define HDA_WIDGET_CONNECTION_LIST (1u<<8)
#define HDA_PIN_OUTPUT (1u<<4)
#define HDA_PIN_CONTROL_OUTPUT_ENABLE (1u<<6)
#define HDA_PCM_16_BIT (1u<<17)
#define HDA_PCM_48_KHZ (1u<<6)
#define HDA_STREAM_FORMAT_PCM (1u<<0)
#define HDA_FORMAT_48K_16BIT_STEREO 0x0011u
#define HDA_WIDGET_MAX 128u
#define HDA_CONNECTION_MAX (HDA_WIDGET_MAX*128u)

struct hda_rirb_entry { uint32_t response, extension; };
struct hda_bdle { uint64_t address; uint32_t length, flags; };
struct hda_widget {
    uint32_t capabilities;
    uint32_t pin_capabilities;
    uint16_t first_connection;
    uint8_t node;
    uint8_t type;
    uint8_t connection_count;
};

static volatile uint32_t corb[HDA_RING_COUNT] __attribute__((aligned(128)));
static volatile struct hda_rirb_entry rirb[HDA_RING_COUNT] __attribute__((aligned(128)));
static volatile struct hda_bdle audio_bdl[2] __attribute__((aligned(128)));
static volatile int16_t audio_samples[HDA_TEST_FRAMES*2u] __attribute__((aligned(128)));
static uintptr_t registers;
static uint64_t register_length;
static uint16_t test_stream_offset;
static uint8_t codec_address;
static uint32_t codec_id;
static uint16_t audio_function_group_count;
static uint16_t widget_count;
static uint16_t output_converter_count;
static uint16_t pin_complex_count;
static struct hda_widget widgets[HDA_WIDGET_MAX];
static uint8_t connections[HDA_CONNECTION_MAX];
static uint16_t connection_used;
static uint8_t output_pin_node;
static uint8_t output_dac_node;
static uint8_t output_path_length;
static bool output_path_found;
static bool output_route_programmed;
static bool converter_format_configured;
static uint16_t converter_format;
static bool output_pin_enabled;
static uint8_t output_route_nodes[HDA_WIDGET_MAX];
static uint8_t output_route_inputs[HDA_WIDGET_MAX];
static uint8_t output_route_node_count;
static uint8_t rirb_read_pointer;
static const char *error;
static bool initialized;

static uint8_t read8(uint16_t offset) {
    return *(volatile uint8_t *)(registers + offset);
}
static uint16_t read16(uint16_t offset) {
    return *(volatile uint16_t *)(registers + offset);
}
static uint32_t read32(uint16_t offset) {
    return *(volatile uint32_t *)(registers + offset);
}
static void write8(uint16_t offset, uint8_t value) {
    *(volatile uint8_t *)(registers + offset) = value;
}
static void write16(uint16_t offset, uint16_t value) {
    *(volatile uint16_t *)(registers + offset) = value;
}
static void write32(uint16_t offset, uint32_t value) {
    *(volatile uint32_t *)(registers + offset) = value;
}
static void io_fence(void) { __asm__ volatile("mfence" ::: "memory"); }
static bool wait_mask(uint16_t offset, uint32_t mask, bool set) {
    for (uint32_t i=0; i<HDA_POLL_LIMIT; ++i) {
        bool current=(read32(offset)&mask)==mask;
        if (current==set) return true;
        __asm__ volatile("pause");
    }
    return false;
}
static bool controller_reset(void) {
    uint32_t control=read32(HDA_GCTL);
    write32(HDA_GCTL,control&~1u);
    if (!wait_mask(HDA_GCTL,1u,false)) { error="controller reset did not assert"; return false; }
    write32(HDA_GCTL,control|1u);
    if (!wait_mask(HDA_GCTL,1u,true)) { error="controller reset did not release"; return false; }
    /* Let the link observe reset deassertion before sampling codec STATESTS. */
    for (uint32_t i=0; i<100000u; ++i) __asm__ volatile("pause");
    if (!read16(HDA_STATESTS)) { error="no codec reported on the HDA link"; return false; }
    return true;
}
static bool ring_start(void) {
    write8(HDA_CORBCTL,0);
    write8(HDA_RIRBCTL,0);
    if (!wait_mask(HDA_CORBCTL,2u,false) || !wait_mask(HDA_RIRBCTL,2u,false)) {
        error="command rings did not stop"; return false;
    }
    uint8_t corb_size=read8(HDA_CORBSIZE), rirb_size=read8(HDA_RIRBCTL+2u);
    if (!(corb_size&0x40u) || !(rirb_size&0x40u)) {
        error="256-entry command rings are unavailable"; return false;
    }
    write8(HDA_CORBSIZE,(uint8_t)((corb_size&0xf0u)|2u));
    write8(HDA_RIRBCTL+2u,(uint8_t)((rirb_size&0xf0u)|2u));
    if ((read8(HDA_CORBSIZE)&3u)!=2u || (read8(HDA_RIRBCTL+2u)&3u)!=2u) {
        error="controller rejected 256-entry command rings"; return false;
    }
    write16(HDA_CORBRP,0x8000u);
    if (!(read16(HDA_CORBRP)&0x8000u)) { error="CORB read pointer reset failed"; return false; }
    write16(HDA_CORBRP,0);
    write16(HDA_CORBWP,0);
    write16(HDA_RIRBWP,0x8000u);
    if (read16(HDA_RIRBWP)&0x8000u) { error="RIRB write pointer reset did not clear"; return false; }
    rirb_read_pointer=0;
    write32(HDA_CORBLBASE,(uint32_t)(uintptr_t)corb);
    write32(HDA_CORBUBASE,(uint32_t)((uint64_t)(uintptr_t)corb>>32));
    write32(HDA_RIRBLBASE,(uint32_t)(uintptr_t)rirb);
    write32(HDA_RIRBUBASE,(uint32_t)((uint64_t)(uintptr_t)rirb>>32));
    write16(HDA_RINTCNT,1);
    io_fence();
    /* Enable response IRQ status even though the kernel polls, so each
       RINTCNT batch can be acknowledged and command DMA can continue. */
    write8(HDA_RIRBCTL,3u);
    write8(HDA_CORBCTL,2u);
    if (!wait_mask(HDA_CORBCTL,2u,true) || !wait_mask(HDA_RIRBCTL,2u,true)) {
        error="command ring DMA did not start"; return false;
    }
    return true;
}
static bool codec_verb(uint8_t address, uint8_t node, uint16_t verb,
                       uint8_t parameter, uint32_t *response) {
    uint16_t write_pointer=read16(HDA_CORBWP)&0xffu;
    uint8_t next=(uint8_t)(write_pointer+1u);
    uint32_t command=((uint32_t)(address&0x0fu)<<28)|((uint32_t)node<<20)|
                     ((uint32_t)(verb&0x0fffu)<<8)|parameter;
    corb[next]=command;
    io_fence();
    write16(HDA_CORBWP,next);
    for (uint32_t i=0; i<HDA_POLL_LIMIT; ++i) {
        uint16_t pointer=read16(HDA_RIRBWP)&0xffu;
        if (pointer!=rirb_read_pointer) {
            io_fence();
            struct hda_rirb_entry entry=rirb[pointer];
            rirb_read_pointer=(uint8_t)pointer;
            /* Acknowledge each response so RINTCNT can admit the next verb. */
            write8(HDA_RIRBSTS,1u);
            if ((entry.extension&0x0fu)!=address || (entry.extension&0x10u)) {
                error="unexpected unsolicited codec response"; return false;
            }
            *response=entry.response;
            return true;
        }
        __asm__ volatile("pause");
    }
    error="codec command timed out";
    return false;
}

static bool codec_verb16(uint8_t address,uint8_t node,uint8_t verb,
                         uint16_t payload,uint32_t *response) {
    uint16_t write_pointer=read16(HDA_CORBWP)&0xffu;
    uint8_t next=(uint8_t)(write_pointer+1u);
    uint32_t command=((uint32_t)(address&0x0fu)<<28)|((uint32_t)node<<20)|
                     ((uint32_t)(verb&0x0fu)<<16)|payload;
    corb[next]=command;
    io_fence();
    write16(HDA_CORBWP,next);
    for (uint32_t i=0;i<HDA_POLL_LIMIT;++i) {
        uint16_t pointer=read16(HDA_RIRBWP)&0xffu;
        if (pointer!=rirb_read_pointer) {
            io_fence();
            struct hda_rirb_entry entry=rirb[pointer];
            rirb_read_pointer=(uint8_t)pointer;
            write8(HDA_RIRBSTS,1u);
            if ((entry.extension&0x0fu)!=address || (entry.extension&0x10u)) {
                error="unexpected unsolicited codec response";
                return false;
            }
            *response=entry.response;
            return true;
        }
        __asm__ volatile("pause");
    }
    error="codec command timed out";
    return false;
}

static bool codec_parameter(uint8_t address,uint8_t node,uint8_t parameter,
                            uint32_t *response) {
    return codec_verb(address,node,HDA_PARAMETER,parameter,response);
}

static bool node_range(uint32_t response,uint8_t *first,uint8_t *count) {
    uint32_t start=(response>>16)&0xffu;
    uint32_t total=response&0xffu;
    if (start>0x7fu || total>0x80u-start) return false;
    *first=(uint8_t)start;
    *count=(uint8_t)total;
    return true;
}

static bool append_connection(struct hda_widget *widget,uint8_t node) {
    if (connection_used>=HDA_CONNECTION_MAX || widget->connection_count==UINT8_MAX) {
        error="HDA connection topology exceeds its bounds"; return false;
    }
    if (!widget->connection_count) widget->first_connection=connection_used;
    connections[connection_used++]=node;
    ++widget->connection_count;
    return true;
}

static bool discover_connections(uint8_t address,struct hda_widget *widget) {
    uint32_t length_response;
    if (!codec_parameter(address,widget->node,HDA_PARAM_CONNECTION_LIST,
                         &length_response)) {
        error="cannot query HDA connection-list length"; return false;
    }
    uint8_t raw_count=(uint8_t)(length_response&0x7fu);
    bool long_form=(length_response&0x80u)!=0;
    uint8_t entries_per_response=long_form?2u:4u;
    uint8_t previous=0;
    bool previous_was_range=false;
    for (uint16_t base=0;base<raw_count;base+=entries_per_response) {
        uint32_t packed;
        if (!codec_verb(address,widget->node,0x0f02u,(uint8_t)base,&packed)) {
            error="cannot query HDA connection-list entries"; return false;
        }
        for (uint8_t slot=0;slot<entries_per_response && base+slot<raw_count;++slot) {
            uint16_t raw=long_form?(uint16_t)(packed>>(slot*16u)):
                                      (uint16_t)(packed>>(slot*8u));
            uint16_t range_mask=long_form?0x8000u:0x0080u;
            uint16_t node_mask=long_form?0x7fffu:0x007fu;
            bool range=(raw&range_mask)!=0;
            uint16_t node=raw&node_mask;
            if (node>0x7fu || (range && (!widget->connection_count ||
                                          previous_was_range || node<previous)) ||
                (!range && node>0x7fu)) {
                error="invalid HDA connection-list entry"; return false;
            }
            if (range) {
                for (uint16_t expanded=(uint16_t)previous+1u;expanded<=node;++expanded)
                    if (!append_connection(widget,(uint8_t)expanded)) return false;
            } else if (!append_connection(widget,(uint8_t)node)) return false;
            previous=(uint8_t)node;
            previous_was_range=range;
        }
    }
    return true;
}

static struct hda_widget *find_widget(uint8_t node) {
    for (uint16_t i=0;i<widget_count;++i)
        if (widgets[i].node==node) return &widgets[i];
    return 0;
}

static bool find_output_path(void) {
    for (uint16_t pin_index=0;pin_index<widget_count;++pin_index) {
        struct hda_widget *pin=&widgets[pin_index];
        if (pin->type!=HDA_WIDGET_PIN_COMPLEX || !(pin->pin_capabilities&HDA_PIN_OUTPUT))
            continue;
        uint8_t queue[HDA_WIDGET_MAX];
        uint8_t depth[HDA_WIDGET_MAX];
        bool visited[HDA_WIDGET_MAX]={0};
        uint8_t parent[HDA_WIDGET_MAX];
        uint8_t selected_input[HDA_WIDGET_MAX];
        for (uint16_t i=0;i<HDA_WIDGET_MAX;++i) parent[i]=UINT8_MAX;
        uint16_t head=0,tail=0;
        queue[tail]=pin->node; depth[tail++]=1;
        visited[pin->node]=true;
        parent[pin->node]=pin->node;
        while (head<tail) {
            uint8_t current=queue[head],path_depth=depth[head++];
            struct hda_widget *widget=find_widget(current);
            if (!widget) continue;
            for (uint16_t i=0;i<widget->connection_count;++i) {
                uint8_t upstream=connections[widget->first_connection+i];
                struct hda_widget *source=find_widget(upstream);
                if (!source) continue;
                if (source->type==HDA_WIDGET_AUDIO_OUTPUT) {
                    struct hda_widget *route_widget=widget;
                    uint8_t chosen_input=(uint8_t)i;
                    output_route_node_count=0;
                    for (;;) {
                        if (output_route_node_count>=HDA_WIDGET_MAX ||
                            parent[route_widget->node]==UINT8_MAX) {
                            output_route_node_count=0;
                            break;
                        }
                        uint8_t route_index=output_route_node_count++;
                        output_route_nodes[route_index]=route_widget->node;
                        output_route_inputs[route_index]=chosen_input;
                        if (route_widget->node==pin->node) break;
                        route_widget=find_widget(parent[route_widget->node]);
                        if (!route_widget) { output_route_node_count=0; break; }
                        chosen_input=selected_input[route_widget->node];
                    }
                    if (!output_route_node_count) continue;
                    output_path_found=true;
                    output_pin_node=pin->node;
                    output_dac_node=source->node;
                    output_path_length=(uint8_t)(output_route_node_count+1u);
                    return true;
                }
                if (!visited[upstream] && tail<HDA_WIDGET_MAX) {
                    visited[upstream]=true;
                    parent[upstream]=current;
                    selected_input[current]= (uint8_t)i;
                    queue[tail]=upstream; depth[tail++]=(uint8_t)(path_depth+1u);
                }
            }
        }
    }
    return false;
}

static bool program_output_route(void) {
    if (!output_path_found) {
        error="no HDA output route is available";
        return false;
    }
    for (uint8_t i=0;i<output_route_node_count;++i) {
        struct hda_widget *widget=find_widget(output_route_nodes[i]);
        if (!widget || output_route_inputs[i]>=widget->connection_count) {
            error="HDA output route selector index is invalid";
            return false;
        }
        if (widget->connection_count<=1u || widget->type==HDA_WIDGET_MIXER ||
            widget->type==HDA_WIDGET_AUDIO_OUTPUT || widget->type==0x05u ||
            widget->type==0x06u || widget->type==0x07u) continue;
        if (widget->type!=HDA_WIDGET_AUDIO_INPUT && widget->type!=HDA_WIDGET_SELECTOR &&
            widget->type!=HDA_WIDGET_PIN_COMPLEX && widget->type<0x0fu) {
            error="HDA route contains a widget without connection-select support";
            return false;
        }
        uint32_t current;
        if (!codec_verb(codec_address,widget->node,0x0f01u,0,&current)) {
            error="cannot read HDA connection selector";
            return false;
        }
        if (!codec_verb(codec_address,widget->node,0x0701u,
                        output_route_inputs[i],&current) ||
            !codec_verb(codec_address,widget->node,0x0f01u,0,&current) ||
            (uint8_t)current!=output_route_inputs[i]) {
            error="HDA connection selector did not read back";
            return false;
        }
    }
    output_route_programmed=true;
    uint32_t current;
    uint32_t pcm_capabilities,stream_formats;
    if (!codec_parameter(codec_address,output_dac_node,HDA_PARAM_SUPPORTED_PCM,
                         &pcm_capabilities) ||
        !codec_parameter(codec_address,output_dac_node,HDA_PARAM_SUPPORTED_FORMATS,
                         &stream_formats)) {
        error="cannot query HDA converter PCM capabilities";
        return false;
    }
    if (!(stream_formats&HDA_STREAM_FORMAT_PCM) ||
        !(pcm_capabilities&HDA_PCM_16_BIT) || !(pcm_capabilities&HDA_PCM_48_KHZ)) {
        error="HDA converter lacks 48 kHz 16-bit PCM";
        return false;
    }
    if (!codec_verb16(codec_address,output_dac_node,0x02u,
                      HDA_FORMAT_48K_16BIT_STEREO,&current) ||
        !codec_verb16(codec_address,output_dac_node,0x0au,0,&current) ||
        (uint16_t)current!=HDA_FORMAT_48K_16BIT_STEREO) {
        error="HDA converter PCM format did not read back";
        return false;
    }
    converter_format=HDA_FORMAT_48K_16BIT_STEREO;
    converter_format_configured=true;
    if (!codec_verb(codec_address,output_pin_node,0x0f07u,0,&current)) {
        error="cannot read HDA pin widget control";
        return false;
    }
    uint8_t control=(uint8_t)current|HDA_PIN_CONTROL_OUTPUT_ENABLE;
    if (!codec_verb(codec_address,output_pin_node,0x0707u,control,&current)) {
        error="cannot enable HDA output pin";
        return false;
    }
    if (!codec_verb(codec_address,output_pin_node,0x0f07u,0,&current) ||
        !((uint8_t)current&HDA_PIN_CONTROL_OUTPUT_ENABLE)) {
        error="HDA output pin enable did not read back";
        return false;
    }
    output_pin_enabled=true;
    return true;
}

static bool discover_widgets(uint8_t address,uint8_t function_group) {
    uint32_t nodes_response;
    uint8_t first,count;
    if (!codec_parameter(address,function_group,HDA_PARAM_SUBORDINATE_NODES,
                         &nodes_response)) {
        if (!error) error="cannot query HDA widget node range";
        return false;
    }
    if (!node_range(nodes_response,&first,&count)) {
        error="invalid HDA widget node range"; return false;
    }
    for (uint16_t offset=0; offset<count; ++offset) {
        if (widget_count>=HDA_WIDGET_MAX) {
            error="HDA widget topology exceeds its bounds"; return false;
        }
        uint8_t node=(uint8_t)(first+offset);
        struct hda_widget *widget=&widgets[widget_count];
        uint32_t capabilities;
        if (!codec_parameter(address,node,HDA_PARAM_WIDGET_CAPABILITIES,
                             &capabilities)) {
            if (!error) error="cannot query HDA widget capabilities";
            return false;
        }
        uint8_t type=(uint8_t)((capabilities>>20)&0x0fu);
        *widget=(struct hda_widget){.capabilities=capabilities,.node=node,.type=type};
        ++widget_count;
        if (type==HDA_WIDGET_AUDIO_OUTPUT) ++output_converter_count;
        if (capabilities&HDA_WIDGET_CONNECTION_LIST) {
            if (!discover_connections(address,widget)) return false;
        }
        if (type==HDA_WIDGET_PIN_COMPLEX) {
            uint32_t pin_capabilities;
            ++pin_complex_count;
            if (!codec_parameter(address,node,HDA_PARAM_PIN_CAPABILITIES,
                                 &pin_capabilities)) {
                error="cannot query HDA pin capabilities"; return false;
            }
            widget->pin_capabilities=pin_capabilities;
        }
    }
    return true;
}

static bool discover_function_groups(uint8_t address) {
    uint32_t groups_response;
    uint8_t first,count;
    if (!codec_parameter(address,0,HDA_PARAM_SUBORDINATE_NODES,
                         &groups_response)) {
        if (!error) error="cannot query HDA function-group node range";
        return false;
    }
    if (!node_range(groups_response,&first,&count)) {
        error="invalid HDA function-group node range"; return false;
    }
    for (uint16_t offset=0; offset<count; ++offset) {
        uint8_t node=(uint8_t)(first+offset);
        uint32_t type;
        if (!codec_parameter(address,node,HDA_PARAM_FUNCTION_GROUP_TYPE,&type)) {
            if (!error) error="cannot query HDA function-group type";
            return false;
        }
        if ((type&0xffu)!=HDA_FUNCTION_GROUP_AUDIO) continue;
        if (audio_function_group_count==UINT16_MAX) {
            error="HDA function-group count overflow"; return false;
        }
        ++audio_function_group_count;
        if (!discover_widgets(address,node)) return false;
    }
    return true;
}

bool aether_hda_init(void) {
    if (initialized) return codec_id!=0;
    initialized=true;
    error="no PCI HDA controller found";
    uint32_t count=aether_pci_count();
    for (uint32_t i=0; i<count; ++i) {
        struct aether_pci_device device;
        uint64_t base,size;
        if (!aether_pci_get(i,&device) || device.class_code!=HDA_DEVICE_CLASS ||
            device.subclass!=HDA_DEVICE_SUBCLASS) continue;
        if (!aether_pci_memory_bar(&device,0,&base,&size) || size<0x60u) {
            error="invalid HDA controller BAR"; continue;
        }
        if (!aether_vm_map_mmio(base,size,&registers)) {
            error="cannot map HDA controller registers"; continue;
        }
        register_length=size;
        uint32_t command;
        if (!aether_pci_read_config32(&device,4,&command) ||
            !aether_pci_write_config16(&device,4,(uint16_t)command|0x0006u)) {
            error="cannot enable HDA PCI memory and bus mastering"; continue;
        }
        if (!controller_reset() || !ring_start()) continue;
        uint16_t codecs=read16(HDA_STATESTS);
        for (uint8_t address=0; address<16; ++address) {
            if (!(codecs&(uint16_t)(1u<<address))) continue;
            uint32_t id;
            if (!codec_verb(address,0,0x0f00u,0,&id)) continue;
            codec_address=address;
            codec_id=id;
            if (!discover_function_groups(address)) return false;
            if (!audio_function_group_count || !widget_count) {
                error="codec has no discoverable audio widgets"; return false;
            }
            (void)find_output_path();
            if (output_path_found && !program_output_route()) return false;
            error=0;
            return true;
        }
    }
    return false;
}
bool aether_hda_present(void) { return codec_id!=0; }
uint8_t aether_hda_codec_address(void) { return codec_address; }
uint32_t aether_hda_codec_id(void) { return codec_id; }
uint16_t aether_hda_audio_function_group_count(void) { return audio_function_group_count; }
uint16_t aether_hda_widget_count(void) { return widget_count; }
uint16_t aether_hda_output_converter_count(void) { return output_converter_count; }
uint16_t aether_hda_pin_complex_count(void) { return pin_complex_count; }
bool aether_hda_output_path_found(void) { return output_path_found; }
bool aether_hda_output_route_programmed(void) { return output_route_programmed; }
bool aether_hda_converter_format_configured(void) { return converter_format_configured; }
uint16_t aether_hda_converter_format(void) { return converter_format; }
uint8_t aether_hda_output_pin_node(void) { return output_pin_node; }
uint8_t aether_hda_output_dac_node(void) { return output_dac_node; }
uint8_t aether_hda_output_path_length(void) { return output_path_length; }
bool aether_hda_output_pin_enabled(void) { return output_pin_enabled; }
const char *aether_hda_error(void) { return error ? error : ""; }

bool aether_hda_test_playback(void) {
    if (!initialized || !codec_id || !output_path_found ||
        !output_route_programmed || !converter_format_configured ||
        !output_pin_enabled) {
        error="HDA output path is not configured";
        return false;
    }
    uint16_t capabilities=read16(HDA_GCAP);
    uint8_t input_streams=(uint8_t)((capabilities>>8)&0x0fu);
    uint8_t output_streams=(uint8_t)((capabilities>>12)&0x0fu);
    uint64_t offset=(uint64_t)HDA_OUTPUT_STREAMS+
                    (uint64_t)input_streams*HDA_STREAM_STRIDE;
    if (!output_streams || offset>register_length ||
        HDA_STREAM_STRIDE>register_length-offset) {
        error="HDA output stream descriptor is unavailable";
        return false;
    }
    test_stream_offset=(uint16_t)offset;
    uint16_t control=read16((uint16_t)offset);
    if (control&HDA_STREAM_RUN) {
        write16((uint16_t)offset,(uint16_t)(control&~HDA_STREAM_RUN));
        if (!wait_mask((uint16_t)offset,HDA_STREAM_RUN,false)) {
            error="HDA output stream did not stop";
            return false;
        }
    }
    write16((uint16_t)offset,HDA_STREAM_RESET);
    if (!wait_mask((uint16_t)offset,HDA_STREAM_RESET,true)) {
        error="HDA output stream reset did not assert";
        return false;
    }
    write16((uint16_t)offset,0);
    if (!wait_mask((uint16_t)offset,HDA_STREAM_RESET,false)) {
        error="HDA output stream reset did not clear";
        return false;
    }

    uint32_t phase=0;
    const uint32_t phase_step=(uint32_t)(((uint64_t)440u<<32)/48000u);
    for (uint32_t frame=0;frame<HDA_TEST_FRAMES;++frame) {
        int16_t sample=(phase&0x80000000u)?6000:-6000;
        audio_samples[frame*2u]=sample;
        audio_samples[frame*2u+1u]=sample;
        phase+=phase_step;
    }
    const uintptr_t pcm_address=(uintptr_t)audio_samples;
    audio_bdl[0]=(struct hda_bdle){.address=pcm_address,.length=HDA_TEST_PCM_BYTES/2u,
                                    .flags=1u};
    audio_bdl[1]=(struct hda_bdle){.address=pcm_address+HDA_TEST_PCM_BYTES/2u,
                                    .length=HDA_TEST_PCM_BYTES/2u,.flags=1u};
    uint32_t response;
    if (!codec_verb(codec_address,output_dac_node,0x0706u,HDA_STREAM_TAG_ONE,&response) ||
        !codec_verb(codec_address,output_dac_node,0x0f06u,0,&response) ||
        (response&0xffu)!=HDA_STREAM_TAG_ONE) {
        error="HDA converter stream tag did not read back";
        return false;
    }

    write32((uint16_t)(offset+0x08u),HDA_TEST_PCM_BYTES);
    write16((uint16_t)(offset+0x0cu),1u);
    write16((uint16_t)(offset+0x12u),HDA_FORMAT_48K_16BIT_STEREO);
    write32((uint16_t)(offset+0x18u),(uint32_t)(uintptr_t)audio_bdl);
    write32((uint16_t)(offset+0x1cu),
            (uint32_t)((uint64_t)(uintptr_t)audio_bdl>>32));
    uint8_t stream_control=(uint8_t)((read8((uint16_t)(offset+2u))&0x0fu)|
                                     HDA_STREAM_TAG_ONE);
    write8((uint16_t)(offset+2u),stream_control);
    if (read16((uint16_t)(offset+0x12u))!=HDA_FORMAT_48K_16BIT_STEREO ||
        read16((uint16_t)(offset+0x0cu))!=1u) {
        error="HDA stream descriptor setup did not read back";
        return false;
    }
    __asm__ volatile("sfence" ::: "memory");
    write16((uint16_t)offset,HDA_STREAM_RUN);
    bool advanced=false,second_half_seen=false,completed_cycle=false;
    uint32_t previous_position=read32((uint16_t)(offset+4u));
    for (uint32_t poll=0;poll<5000u;++poll) {
        if (read8((uint16_t)(offset+3u))&HDA_STREAM_FIFO_READY) {
            uint32_t position=read32((uint16_t)(offset+4u));
            if (position>=128u) advanced=true;
            if (position>=HDA_TEST_PCM_BYTES/2u) second_half_seen=true;
            else if (second_half_seen && previous_position>=HDA_TEST_PCM_BYTES/2u &&
                     position<HDA_TEST_PCM_BYTES/4u) completed_cycle=true;
            previous_position=position;
            if (completed_cycle) break;
        }
        if (!aether_lapic_delay_us(100u)) break;
    }
    control=read16((uint16_t)offset);
    write16((uint16_t)offset,(uint16_t)(control&~HDA_STREAM_RUN));
    if (!wait_mask((uint16_t)offset,HDA_STREAM_RUN,false)) {
        error="HDA output stream could not stop after test playback";
        return false;
    }
    if (!advanced || !completed_cycle) {
        if (!(read8((uint16_t)(offset+3u))&HDA_STREAM_FIFO_READY))
            error="HDA output stream FIFO did not become ready";
        else if (!advanced)
            error="HDA output DMA position did not advance";
        else
            error="HDA output DMA did not complete a cyclic buffer pass";
        return false;
    }
    error=0;
    return true;
}

void aether_hda_test_stream_debug(uint16_t *gcap,uint32_t *position,
                                  uint16_t *control,uint8_t *status) {
    if (gcap) *gcap=read16(HDA_GCAP);
    if (position) *position=read32((uint16_t)(test_stream_offset+4u));
    if (control) *control=read16(test_stream_offset);
    if (status) *status=read8((uint16_t)(test_stream_offset+3u));
}
