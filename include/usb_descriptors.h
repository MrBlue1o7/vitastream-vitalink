#include "uvc.h"
#include "uac.h"

/*
 * USB definitions
 */

#define USB_DT_CS_DEVICE		(USB_CTRLTYPE_TYPE_CLASS | USB_DT_DEVICE)
#define USB_DT_CS_CONFIG		(USB_CTRLTYPE_TYPE_CLASS | USB_DT_CONFIG)
#define USB_DT_CS_STRING		(USB_CTRLTYPE_TYPE_CLASS | USB_DT_STRING)
#define USB_DT_CS_INTERFACE		(USB_CTRLTYPE_TYPE_CLASS | USB_DT_INTERFACE)
#define USB_DT_CS_ENDPOINT		(USB_CTRLTYPE_TYPE_CLASS | USB_DT_ENDPOINT)

/*
 * UVC Configurable options
 */

#define CONTROL_INTERFACE 		0
#define STREAM_INTERFACE		1
#define AUDIO_CONTROL_INTERFACE		2
#define AUDIO_STREAM_INTERFACE		3
#define VITALINK_INPUT_INTERFACE	4	/* vendor class, wired controls */

/* Vita Link input OUT endpoint. Interrupt by default; VITALINK_INPUT_BULK=1
 * builds a bulk fallback in case SceUdcd rejects interrupt OUT on this UDC. */
#ifdef VITALINK_INPUT_BULK
#define VL_INPUT_EP_TYPE	USB_ENDPOINT_TYPE_BULK
#define VL_INPUT_EP_MPS_HI	0x200
#define VL_INPUT_EP_INTERVAL_HI	0x00
#define VL_INPUT_EP_INTERVAL_FS	0x00
#else
#define VL_INPUT_EP_TYPE	USB_ENDPOINT_TYPE_INTERRUPT
#define VL_INPUT_EP_MPS_HI	0x40
#define VL_INPUT_EP_INTERVAL_HI	0x04	/* 2^(4-1) microframes = 1 ms */
#define VL_INPUT_EP_INTERVAL_FS	0x01	/* 1 ms */
#endif

/*
 * Mirror mode (VITALINK_MIRROR=1, bcdDevice 0x0102). Alternate setting 1 of the vendor interface
 * carries the Deck's screen: the same endpoint number as the control packets, but bulk and larger,
 * which is exactly what an alternate setting is for. The interface and endpoint descriptors below
 * exist in every build; only the alternate-setting table decides whether a host can select them,
 * so a default build serializes precisely what it did before.
 */
#define VL_MIRROR_ALTERNATE	1
#define VL_MIRROR_EP_TYPE	USB_ENDPOINT_TYPE_BULK
#define VL_MIRROR_EP_MPS_HI	0x200
#define VL_MIRROR_EP_MPS_FS	0x40

#ifdef VITALINK_MIRROR
#define VL_DEVICE_BCD		0x0102	/* mirror mode: frames to the Vita, controller state over EP0 */
#define VL_MIRROR_SETTINGS	2	/* alternate settings 0 and 1 exist on interface 4 */
#define VL_MIRROR_BYTES		(USB_DT_INTERFACE_SIZE + USB_DT_ENDPOINT_SIZE)
#else
#define VL_DEVICE_BCD		0x0101	/* display request (packet byte 19) */
#define VL_MIRROR_SETTINGS	1
#define VL_MIRROR_BYTES		0
#endif

#define INTERFACE_CTRL_ID		0
#define INPUT_TERMINAL_ID		1
#define OUTPUT_TERMINAL_ID		2

#define AUDIO_INPUT_TERMINAL_ID		1
#define AUDIO_OUTPUT_TERMINAL_ID	2

#define FORMAT_INDEX_UNCOMPRESSED_NV12	1

/*
 * Helper macros
 */

#define VIDEO_FRAME_SIZE_NV12(w, h)		(((w) * (h) * 3) / 2)

#define FRAME_BITRATE(w, h, bpp, interval)	(((w) * (h) * (bpp)) / ((interval) * 100 * 1E-9))
#define FPS_TO_INTERVAL(fps)			((1E9 / 100) / (fps))

/* Interface Association Descriptor */
static
unsigned char interface_association_descriptor[] = {
	UVC_INTERFACE_ASSOCIATION_DESC_SIZE,		/* Descriptor Size: 8 */
	UVC_INTERFACE_ASSOCIATION_DESCRIPTOR_TYPE,	/* Interface Association Descr Type: 11 */
	0x00,						/* I/f number of first VideoControl i/f */
	0x02,						/* Number of Video i/f */
	USB_CLASS_VIDEO,				/* CC_VIDEO : Video i/f class code */
	UVC_SC_VIDEO_INTERFACE_COLLECTION,		/* SC_VIDEO_INTERFACE_COLLECTION : Subclass code */
	UVC_PC_PROTOCOL_UNDEFINED,			/* Protocol : Not used */
	0x00,						/* String desc index for interface */
};

/*
 * SceUdcd ignores the configuration descriptor's extra field on firmware
 * 3.60. The existing descriptor hook inserts the UVC IAD after the
 * configuration descriptor. The UAC IAD is attached to the video endpoint so
 * that SceUdcd serializes it immediately before the AudioControl interface.
 */
static const unsigned char audio_interface_association_descriptor[] = {
	0x08,						/* bLength */
	UAC_INTERFACE_ASSOCIATION_DESCRIPTOR_TYPE,	/* bDescriptorType */
	AUDIO_CONTROL_INTERFACE,			/* bFirstInterface */
	0x02,						/* bInterfaceCount */
	USB_CLASS_AUDIO,				/* bFunctionClass */
	0x00,						/* bFunctionSubClass */
	0x00,						/* bFunctionProtocol */
	0x00,						/* iFunction */
};

static const unsigned char audio_control_descriptors[] = {
	/* Class-specific AudioControl header */
	0x09, UAC_CS_INTERFACE, UAC_AC_HEADER,
	0x00, 0x01,					/* bcdADC 1.00 */
	0x1E, 0x00,					/* wTotalLength */
	0x01, AUDIO_STREAM_INTERFACE,

	/* Stereo line input terminal: the Vita's final output mix */
	0x0C, UAC_CS_INTERFACE, UAC_AC_INPUT_TERMINAL,
	AUDIO_INPUT_TERMINAL_ID,
	(UAC_TERMINAL_LINE_CONNECTOR & 0xFF),
	(UAC_TERMINAL_LINE_CONNECTOR >> 8),
	0x00,						/* bAssocTerminal */
	UAC_CHANNEL_COUNT,
	0x03, 0x00,					/* left + right front */
	0x00,						/* iChannelNames */
	0x00,						/* iTerminal */

	/* USB streaming output terminal */
	0x09, UAC_CS_INTERFACE, UAC_AC_OUTPUT_TERMINAL,
	AUDIO_OUTPUT_TERMINAL_ID,
	(UAC_TERMINAL_USB_STREAMING & 0xFF),
	(UAC_TERMINAL_USB_STREAMING >> 8),
	0x00,						/* bAssocTerminal */
	AUDIO_INPUT_TERMINAL_ID,				/* bSourceID */
	0x00,						/* iTerminal */
};

static const unsigned char audio_streaming_descriptors[] = {
	/* AS general descriptor */
	0x07, UAC_CS_INTERFACE, UAC_AS_GENERAL,
	AUDIO_OUTPUT_TERMINAL_ID,				/* bTerminalLink */
	0x01,						/* bDelay */
	(UAC_FORMAT_PCM & 0xFF), (UAC_FORMAT_PCM >> 8),

	/* Type I, stereo, signed 16-bit PCM at one discrete rate */
	0x0B, UAC_CS_INTERFACE, UAC_AS_FORMAT_TYPE,
	UAC_FORMAT_TYPE_I,
	UAC_CHANNEL_COUNT,
	UAC_BYTES_PER_SAMPLE,
	0x10,						/* bBitResolution */
	0x01,						/* bSamFreqType */
	(UAC_SAMPLE_RATE & 0xFF),
	((UAC_SAMPLE_RATE >> 8) & 0xFF),
	((UAC_SAMPLE_RATE >> 16) & 0xFF),
};

/*
 * SceUdcd always serializes the standard seven-byte endpoint body and then
 * appends this block. The first two bytes complete the UAC1 nine-byte standard
 * endpoint descriptor; the remaining seven are its class-specific descriptor.
 */
static const unsigned char audio_endpoint_descriptors[] = {
	0x00,						/* bRefresh */
	0x00,						/* bSynchAddress */
	0x07, UAC_CS_ENDPOINT, UAC_ENDPOINT_GENERAL,
	0x00,						/* bmAttributes */
	0x00,						/* bLockDelayUnits */
	0x00, 0x00,					/* wLockDelay */
};

_Static_assert(sizeof(interface_association_descriptor) == 8,
	"unexpected UVC IAD size");
_Static_assert(sizeof(audio_interface_association_descriptor) == 8,
	"unexpected UAC IAD size");
_Static_assert(sizeof(audio_control_descriptors) == 30,
	"unexpected UAC AudioControl descriptor size");
_Static_assert(sizeof(audio_streaming_descriptors) == 18,
	"unexpected UAC AudioStreaming descriptor size");
_Static_assert(sizeof(audio_endpoint_descriptors) == 9,
	"unexpected UAC endpoint extension size");

DECLARE_UVC_HEADER_DESCRIPTOR(1);

static struct __attribute__((packed)) {
	struct UVC_HEADER_DESCRIPTOR(1) header_descriptor;
	struct uvc_input_terminal_descriptor input_terminal_descriptor;
	struct uvc_output_terminal_descriptor output_terminal_descriptor;
} video_control_descriptors = {
	.header_descriptor = {
		.bLength			= sizeof(video_control_descriptors.header_descriptor),
		.bDescriptorType		= USB_DT_CS_INTERFACE,
		.bDescriptorSubType		= UVC_VC_HEADER,
		.bcdUVC				= 0x0110,
		.wTotalLength			= sizeof(video_control_descriptors),
		.dwClockFrequency		= 48000000,
		.bInCollection			= 1,
		.baInterfaceNr			= {STREAM_INTERFACE},
	},
	.input_terminal_descriptor = {
		.bLength			= sizeof(video_control_descriptors.input_terminal_descriptor),
		.bDescriptorType		= USB_DT_CS_INTERFACE,
		.bDescriptorSubType		= UVC_VC_INPUT_TERMINAL,
		.bTerminalID			= INPUT_TERMINAL_ID,
		.wTerminalType			= UVC_ITT_VENDOR_SPECIFIC,
		.bAssocTerminal			= 0,
		.iTerminal			= 0,
	},
	.output_terminal_descriptor = {
		.bLength			= sizeof(video_control_descriptors.output_terminal_descriptor),
		.bDescriptorType		= USB_DT_CS_INTERFACE,
		.bDescriptorSubType		= UVC_VC_OUTPUT_TERMINAL,
		.bTerminalID			= OUTPUT_TERMINAL_ID,
		.wTerminalType			= UVC_TT_STREAMING,
		.bAssocTerminal			= 0,
		.bSourceID			= INPUT_TERMINAL_ID,
		.iTerminal			= 0,
	},
};

DECLARE_UVC_INPUT_HEADER_DESCRIPTOR(1, 1);
DECLARE_UVC_FRAME_UNCOMPRESSED(2);

static struct __attribute__((packed)) {
	struct UVC_INPUT_HEADER_DESCRIPTOR(1, 1) input_header_descriptor;
	struct uvc_format_uncompressed format_uncompressed_nv12;
	struct UVC_FRAME_UNCOMPRESSED(2) frames_uncompressed_nv12[5];
	struct uvc_color_matching_descriptor format_uncompressed_nv12_color_matching;
} video_streaming_descriptors = {
	.input_header_descriptor = {
		.bLength			= sizeof(video_streaming_descriptors.input_header_descriptor),
		.bDescriptorType		= USB_DT_CS_INTERFACE,
		.bDescriptorSubType		= UVC_VS_INPUT_HEADER,
		.bNumFormats			= 1,
		.wTotalLength			= sizeof(video_streaming_descriptors),
		.bEndpointAddress		= USB_ENDPOINT_IN | 0x01,
		.bmInfo				= 0,
		.bTerminalLink			= OUTPUT_TERMINAL_ID,
		.bStillCaptureMethod		= 0,
		.bTriggerSupport		= 0,
		.bTriggerUsage			= 0,
		.bControlSize			= 1,
		.bmaControls			= {{0}, },
	},
	.format_uncompressed_nv12 = {
		.bLength			= sizeof(video_streaming_descriptors.format_uncompressed_nv12),
		.bDescriptorType		= USB_DT_CS_INTERFACE,
		.bDescriptorSubType		= UVC_VS_FORMAT_UNCOMPRESSED,
		.bFormatIndex			= FORMAT_INDEX_UNCOMPRESSED_NV12,
		.bNumFrameDescriptors		= 5,
		.guidFormat			= UVC_GUID_FORMAT_NV12,
		.bBitsPerPixel			= 12,
		.bDefaultFrameIndex		= 1,
		.bAspectRatioX			= 0,
		.bAspectRatioY			= 0,
		.bmInterfaceFlags		= 0,
		.bCopyProtect			= 0,
	},
	.frames_uncompressed_nv12 = {
		(struct UVC_FRAME_UNCOMPRESSED(2)){
			.bLength			= UVC_DT_FRAME_UNCOMPRESSED_SIZE(2),
			.bDescriptorType		= USB_DT_CS_INTERFACE,
			.bDescriptorSubType		= UVC_VS_FRAME_UNCOMPRESSED,
			.bFrameIndex			= 1,
			.bmCapabilities			= 0,
			.wWidth				= 960,
			.wHeight			= 544,
			.dwMinBitRate			= FRAME_BITRATE(960, 544, 12, FPS_TO_INTERVAL(30)),
			.dwMaxBitRate			= FRAME_BITRATE(960, 544, 12, FPS_TO_INTERVAL(60)),
			.dwMaxVideoFrameBufferSize	= VIDEO_FRAME_SIZE_NV12(960, 544),
			.dwDefaultFrameInterval		= FPS_TO_INTERVAL(60),
			.bFrameIntervalType		= 2,
			.dwFrameInterval		= {FPS_TO_INTERVAL(60), FPS_TO_INTERVAL(30)},
		},
		(struct UVC_FRAME_UNCOMPRESSED(2)){
			.bLength			= UVC_DT_FRAME_UNCOMPRESSED_SIZE(2),
			.bDescriptorType		= USB_DT_CS_INTERFACE,
			.bDescriptorSubType		= UVC_VS_FRAME_UNCOMPRESSED,
			.bFrameIndex			= 2,
			.bmCapabilities			= 0,
			.wWidth				= 896,
			.wHeight			= 504,
			.dwMinBitRate			= FRAME_BITRATE(896, 504, 12, FPS_TO_INTERVAL(30)),
			.dwMaxBitRate			= FRAME_BITRATE(896, 504, 12, FPS_TO_INTERVAL(60)),
			.dwMaxVideoFrameBufferSize	= VIDEO_FRAME_SIZE_NV12(896, 504),
			.dwDefaultFrameInterval		= FPS_TO_INTERVAL(60),
			.bFrameIntervalType		= 2,
			.dwFrameInterval		= {FPS_TO_INTERVAL(60), FPS_TO_INTERVAL(30)},
		},
		(struct UVC_FRAME_UNCOMPRESSED(2)){
			.bLength			= UVC_DT_FRAME_UNCOMPRESSED_SIZE(2),
			.bDescriptorType		= USB_DT_CS_INTERFACE,
			.bDescriptorSubType		= UVC_VS_FRAME_UNCOMPRESSED,
			.bFrameIndex			= 3,
			.bmCapabilities			= 0,
			.wWidth				= 864,
			.wHeight			= 488,
			.dwMinBitRate			= FRAME_BITRATE(864, 488, 12, FPS_TO_INTERVAL(30)),
			.dwMaxBitRate			= FRAME_BITRATE(864, 488, 12, FPS_TO_INTERVAL(60)),
			.dwMaxVideoFrameBufferSize	= VIDEO_FRAME_SIZE_NV12(864, 488),
			.dwDefaultFrameInterval		= FPS_TO_INTERVAL(60),
			.bFrameIntervalType		= 2,
			.dwFrameInterval		= {FPS_TO_INTERVAL(60), FPS_TO_INTERVAL(30)},
		},
		(struct UVC_FRAME_UNCOMPRESSED(2)){
			.bLength			= UVC_DT_FRAME_UNCOMPRESSED_SIZE(2),
			.bDescriptorType		= USB_DT_CS_INTERFACE,
			.bDescriptorSubType		= UVC_VS_FRAME_UNCOMPRESSED,
			.bFrameIndex			= 4,
			.bmCapabilities			= 0,
			.wWidth				= 480,
			.wHeight			= 272,
			.dwMinBitRate			= FRAME_BITRATE(480, 272, 12, FPS_TO_INTERVAL(30)),
			.dwMaxBitRate			= FRAME_BITRATE(480, 272, 12, FPS_TO_INTERVAL(60)),
			.dwMaxVideoFrameBufferSize	= VIDEO_FRAME_SIZE_NV12(480, 272),
			.dwDefaultFrameInterval		= FPS_TO_INTERVAL(60),
			.bFrameIntervalType		= 2,
			.dwFrameInterval		= {FPS_TO_INTERVAL(60), FPS_TO_INTERVAL(30)},
		},
		(struct UVC_FRAME_UNCOMPRESSED(2)){
			.bLength			= UVC_DT_FRAME_UNCOMPRESSED_SIZE(2),
			.bDescriptorType		= USB_DT_CS_INTERFACE,
			.bDescriptorSubType		= UVC_VS_FRAME_UNCOMPRESSED,
			.bFrameIndex			= 5,
			.bmCapabilities			= 0,
			.wWidth				= 1280,
			.wHeight			= 720,
			.dwMinBitRate			= FRAME_BITRATE(1280, 720, 12, FPS_TO_INTERVAL(20)),
			.dwMaxBitRate			= FRAME_BITRATE(1280, 720, 12, FPS_TO_INTERVAL(30)),
			.dwMaxVideoFrameBufferSize	= VIDEO_FRAME_SIZE_NV12(1280, 720),
			.dwDefaultFrameInterval		= FPS_TO_INTERVAL(30),
			.bFrameIntervalType		= 2,
			.dwFrameInterval		= {FPS_TO_INTERVAL(30), FPS_TO_INTERVAL(20)},
		},
	},
	.format_uncompressed_nv12_color_matching = {
		.bLength			= sizeof(video_streaming_descriptors.format_uncompressed_nv12_color_matching),
		.bDescriptorType		= USB_DT_CS_INTERFACE,
		.bDescriptorSubType		= UVC_VS_COLORFORMAT,
		.bColorPrimaries		= 0,
		.bTransferCharacteristics	= 0,
		.bMatrixCoefficients		= 0,
	},
};

/* Endpoint blocks */
static
struct SceUdcdEndpoint endpoints[4] = {
	{USB_ENDPOINT_OUT, 0, 0, 0},
	{USB_ENDPOINT_IN, 1, 0, 0},
	{USB_ENDPOINT_IN, 2, 0, 0},
	{USB_ENDPOINT_OUT, 3, 0, 0},	/* Vita Link input */
};

/* Interface */
static
struct SceUdcdInterface interface = {
	.expectNumber		= -1,
	.interfaceNumber	= 0,
	.numInterfaces		= 5
};

/* String descriptors */
static
struct SceUdcdStringDescriptor string_descriptor_product = {
	22,
	USB_DT_STRING,
	{'v', 'i', 't', 'a', 's', 't', 'r', 'e', 'a', 'm'}
};

static
struct SceUdcdStringDescriptor string_descriptor_serial = {
	22,
	USB_DT_STRING,
	{'v', 'i', 't', 'a', 's', 't', 'r', 'e', 'a', 'm'}
};

/* Hi-Speed device descriptor */
static
struct SceUdcdDeviceDescriptor devdesc_hi = {
	USB_DT_DEVICE_SIZE,
	USB_DT_DEVICE,
	0x200,				/* bcdUSB */
	USB_DEVICE_CLASS_MISCELLANEOUS,	/* bDeviceClass (Miscellaneous Device Class)*/
	0x02,				/* bDeviceSubClass (Common Class) */
	0x01,				/* bDeviceProtocol (Interface Association Descriptor) */
	64,				/* bMaxPacketSize0 */
	0,				/* idProduct */
	0,				/* idVendor */
	VL_DEVICE_BCD,			/* 0x0101 display request, 0x0102 also mirror mode */
	0,				/* iManufacturer */
	2,				/* iProduct */
	3,				/* iSerialNumber */
	1				/* bNumConfigurations */
};

/* Hi-Speed endpoint descriptors */
static
struct SceUdcdEndpointDescriptor endpdesc_hi[5] = {
	/* Video Streaming endpoints */
	{
		USB_DT_ENDPOINT_SIZE,
		USB_DT_ENDPOINT,
		USB_ENDPOINT_IN | 0x01,		/* bEndpointAddress */
		USB_ENDPOINT_TYPE_BULK,		/* bmAttributes */
		0x200,				/* wMaxPacketSize */
		0x00,				/* bInterval */
		(unsigned char *)audio_interface_association_descriptor,
		sizeof(audio_interface_association_descriptor)
	},
	/* Audio Streaming endpoint */
	{
		USB_DT_ENDPOINT_AUDIO_SIZE,
		USB_DT_ENDPOINT,
		USB_ENDPOINT_IN | 0x02,		/* logical address; host sees 0x83 */
		UAC_ENDPOINT_ASYNC_ISOCHRONOUS_IN,
		UAC_MAX_PACKET_SIZE,
		0x04,				/* one transaction every 1 ms */
		(unsigned char *)audio_endpoint_descriptors,
		sizeof(audio_endpoint_descriptors)
	},
	/* Vita Link input endpoint (plain 7-byte descriptor, no extra) */
	{
		USB_DT_ENDPOINT_SIZE,
		USB_DT_ENDPOINT,
		USB_ENDPOINT_OUT | 0x03,		/* logical; SceUdcd assigns the host address */
		VL_INPUT_EP_TYPE,
		VL_INPUT_EP_MPS_HI,
		VL_INPUT_EP_INTERVAL_HI,
		NULL,
		0
	},
	/* Vita Link mirror: the same endpoint as alternate setting 1, bulk and full-size */
	{
		USB_DT_ENDPOINT_SIZE,
		USB_DT_ENDPOINT,
		USB_ENDPOINT_OUT | 0x03,
		VL_MIRROR_EP_TYPE,
		VL_MIRROR_EP_MPS_HI,
		0x00,
		NULL,
		0
	},
	{
		0,
	}
};

/* Hi-Speed interface descriptor */
static
struct SceUdcdInterfaceDescriptor interdesc_hi[8] = {
	{	/* Standard Video Control Interface Descriptor */
		USB_DT_INTERFACE_SIZE,
		USB_DT_INTERFACE,
		CONTROL_INTERFACE,		/* bInterfaceNumber */
		0,				/* bAlternateSetting */
		0,				/* bNumEndpoints */
		USB_CLASS_VIDEO,		/* bInterfaceClass */
		UVC_SC_VIDEOCONTROL,		/* bInterfaceSubClass */
		UVC_PC_PROTOCOL_UNDEFINED,	/* bInterfaceProtocol */
		0,				/* iInterface */
		NULL,				/* endpoints */
		(void *)&video_control_descriptors,
		sizeof(video_control_descriptors)
	},
	{	/* Standard Video Streaming Interface Descriptor */
		/* Alternate setting 0 = Operational Setting */
		USB_DT_INTERFACE_SIZE,
		USB_DT_INTERFACE,
		STREAM_INTERFACE,		/* bInterfaceNumber */
		0,				/* bAlternateSetting */
		1,				/* bNumEndpoints */
		USB_CLASS_VIDEO,		/* bInterfaceClass */
		UVC_SC_VIDEOSTREAMING,		/* bInterfaceSubClass */
		UVC_PC_PROTOCOL_UNDEFINED,	/* bInterfaceProtocol */
		0,				/* iInterface */
		&endpdesc_hi[0],		/* endpoints */
		(void *)&video_streaming_descriptors,
		sizeof(video_streaming_descriptors)
	},
	{	/* Standard Audio Control Interface Descriptor */
		USB_DT_INTERFACE_SIZE,
		USB_DT_INTERFACE,
		AUDIO_CONTROL_INTERFACE,
		0,
		0,
		USB_CLASS_AUDIO,
		UAC_SUBCLASS_AUDIOCONTROL,
		0,
		0,
		NULL,
		(unsigned char *)audio_control_descriptors,
		sizeof(audio_control_descriptors)
	},
	{	/* Audio Streaming alternate setting 0: idle */
		USB_DT_INTERFACE_SIZE,
		USB_DT_INTERFACE,
		AUDIO_STREAM_INTERFACE,
		0,
		0,
		USB_CLASS_AUDIO,
		UAC_SUBCLASS_AUDIOSTREAMING,
		0,
		0,
		NULL,
		NULL,
		0
	},
	{	/* Audio Streaming alternate setting 1: PCM streaming */
		USB_DT_INTERFACE_SIZE,
		USB_DT_INTERFACE,
		AUDIO_STREAM_INTERFACE,
		1,
		1,
		USB_CLASS_AUDIO,
		UAC_SUBCLASS_AUDIOSTREAMING,
		0,
		0,
		&endpdesc_hi[1],
		(unsigned char *)audio_streaming_descriptors,
		sizeof(audio_streaming_descriptors)
	},
	{	/* Vita Link input: vendor-specific, one OUT endpoint */
		USB_DT_INTERFACE_SIZE,
		USB_DT_INTERFACE,
		VITALINK_INPUT_INTERFACE,
		0,
		1,
		0xFF,				/* bInterfaceClass: vendor specific */
		'V',				/* bInterfaceSubClass: Vita Link */
		'L',				/* bInterfaceProtocol */
		0,
		&endpdesc_hi[2],
		NULL,
		0
	},
	{	/* Vita Link mirror: alternate setting 1 of the same vendor interface */
		USB_DT_INTERFACE_SIZE,
		USB_DT_INTERFACE,
		VITALINK_INPUT_INTERFACE,
		VL_MIRROR_ALTERNATE,
		1,
		0xFF,
		'V',
		'L',
		0,
		&endpdesc_hi[3],
		NULL,
		0
	},
	{
		0
	}
};

/* Hi-Speed settings */
static
struct SceUdcdInterfaceSettings settings_hi[5] = {
	{&interdesc_hi[0], 0, 1},
	{&interdesc_hi[1], 0, 1},
	{&interdesc_hi[2], 0, 1},
	{&interdesc_hi[3], 0, 2},
	{&interdesc_hi[5], 0, VL_MIRROR_SETTINGS},	/* Vita Link input (+ mirror alternate) */
};

#define UAC_CONFIG_DESCRIPTOR_LENGTH					\
	(USB_DT_CONFIG_SIZE + 6 * USB_DT_INTERFACE_SIZE +		\
	 3 * USB_DT_ENDPOINT_SIZE +					\
	 sizeof(video_control_descriptors) +				\
	 sizeof(video_streaming_descriptors) +				\
	 sizeof(audio_interface_association_descriptor) +		\
	 sizeof(audio_control_descriptors) +				\
	 sizeof(audio_streaming_descriptors) +				\
	 sizeof(audio_endpoint_descriptors) +				\
	 VL_MIRROR_BYTES)

_Static_assert(UAC_CONFIG_DESCRIPTOR_LENGTH == 396 + VL_MIRROR_BYTES,
	"unexpected source configuration descriptor length");

/* Hi-Speed configuration descriptor */
static
struct SceUdcdConfigDescriptor confdesc_hi = {
	USB_DT_CONFIG_SIZE,
	USB_DT_CONFIG,
	UAC_CONFIG_DESCRIPTOR_LENGTH,	/* wTotalLength; UVC IAD added by hook */
	5,			/* bNumInterfaces (4 stock + Vita Link input) */
	1,			/* bConfigurationValue */
	0,			/* iConfiguration */
	0x80,			/* bmAttributes */
	250,			/* bMaxPower */
	&settings_hi[0],
	interface_association_descriptor,
	sizeof(interface_association_descriptor)
};

/* Hi-Speed configuration */
static
struct SceUdcdConfiguration config_hi = {
	&confdesc_hi,
	&settings_hi[0],
	&interdesc_hi[0],
	&endpdesc_hi[0]
};

/* Full-Speed device descriptor */
static
struct SceUdcdDeviceDescriptor devdesc_full = {
	USB_DT_DEVICE_SIZE,
	USB_DT_DEVICE,
	0x200,				/* bcdUSB (should be 0x110 but the PSVita freezes otherwise) */
	USB_DEVICE_CLASS_MISCELLANEOUS,	/* bDeviceClass (Miscellaneous Device Class)*/
	0x02,				/* bDeviceSubClass (Common Class) */
	0x01,				/* bDeviceProtocol (Interface Association Descriptor) */
	0x40,				/* bMaxPacketSize0 */
	0,				/* idProduct */
	0,				/* idVendor */
	VL_DEVICE_BCD,			/* 0x0101 display request, 0x0102 also mirror mode */
	0,				/* iManufacturer */
	2,				/* iProduct */
	3,				/* iSerialNumber */
	1				/* bNumConfigurations */
};

/* Full-Speed endpoint descriptors */
static
struct SceUdcdEndpointDescriptor endpdesc_full[5] = {
	/* Video Streaming endpoints */
	{
		USB_DT_ENDPOINT_SIZE,
		USB_DT_ENDPOINT,
		USB_ENDPOINT_IN | 0x01,		/* bEndpointAddress */
		USB_ENDPOINT_TYPE_BULK,		/* bmAttributes */
		0x40,				/* wMaxPacketSize */
		0x00,				/* bInterval */
		(unsigned char *)audio_interface_association_descriptor,
		sizeof(audio_interface_association_descriptor)
	},
	/* Audio Streaming endpoint */
	{
		USB_DT_ENDPOINT_AUDIO_SIZE,
		USB_DT_ENDPOINT,
		USB_ENDPOINT_IN | 0x02,		/* logical address; host sees 0x83 */
		UAC_ENDPOINT_ASYNC_ISOCHRONOUS_IN,
		UAC_MAX_PACKET_SIZE,
		0x01,				/* one transaction every 1 ms */
		(unsigned char *)audio_endpoint_descriptors,
		sizeof(audio_endpoint_descriptors)
	},
	/* Vita Link input endpoint (plain 7-byte descriptor, no extra) */
	{
		USB_DT_ENDPOINT_SIZE,
		USB_DT_ENDPOINT,
		USB_ENDPOINT_OUT | 0x03,		/* logical; SceUdcd assigns the host address */
		VL_INPUT_EP_TYPE,
		0x40,
		VL_INPUT_EP_INTERVAL_FS,
		NULL,
		0
	},
	/* Vita Link mirror: the same endpoint as alternate setting 1, bulk and full-size */
	{
		USB_DT_ENDPOINT_SIZE,
		USB_DT_ENDPOINT,
		USB_ENDPOINT_OUT | 0x03,
		VL_MIRROR_EP_TYPE,
		VL_MIRROR_EP_MPS_FS,
		0x00,
		NULL,
		0
	},
	{
		0,
	}
};

/* Full-Speed interface descriptor */
static
struct SceUdcdInterfaceDescriptor interdesc_full[8] = {
	{	/* Standard Video Control Interface Descriptor */
		USB_DT_INTERFACE_SIZE,
		USB_DT_INTERFACE,
		CONTROL_INTERFACE,		/* bInterfaceNumber */
		0,				/* bAlternateSetting */
		0,				/* bNumEndpoints */
		USB_CLASS_VIDEO,		/* bInterfaceClass */
		UVC_SC_VIDEOCONTROL,		/* bInterfaceSubClass */
		UVC_PC_PROTOCOL_UNDEFINED,	/* bInterfaceProtocol */
		0,				/* iInterface */
		NULL,				/* endpoints */
		(void *)&video_control_descriptors,
		sizeof(video_control_descriptors)
	},
	{	/* Standard Video Streaming Interface Descriptor */
		/* Alternate setting 0 = Operational Setting */
		USB_DT_INTERFACE_SIZE,
		USB_DT_INTERFACE,
		STREAM_INTERFACE,		/* bInterfaceNumber */
		0,				/* bAlternateSetting */
		1,				/* bNumEndpoints */
		USB_CLASS_VIDEO,		/* bInterfaceClass */
		UVC_SC_VIDEOSTREAMING,		/* bInterfaceSubClass */
		UVC_PC_PROTOCOL_UNDEFINED,	/* bInterfaceProtocol */
		0,				/* iInterface */
		&endpdesc_full[0],		/* endpoints */
		(void *)&video_streaming_descriptors,
		sizeof(video_streaming_descriptors)
	},
	{	/* Standard Audio Control Interface Descriptor */
		USB_DT_INTERFACE_SIZE,
		USB_DT_INTERFACE,
		AUDIO_CONTROL_INTERFACE,
		0,
		0,
		USB_CLASS_AUDIO,
		UAC_SUBCLASS_AUDIOCONTROL,
		0,
		0,
		NULL,
		(unsigned char *)audio_control_descriptors,
		sizeof(audio_control_descriptors)
	},
	{	/* Audio Streaming alternate setting 0: idle */
		USB_DT_INTERFACE_SIZE,
		USB_DT_INTERFACE,
		AUDIO_STREAM_INTERFACE,
		0,
		0,
		USB_CLASS_AUDIO,
		UAC_SUBCLASS_AUDIOSTREAMING,
		0,
		0,
		NULL,
		NULL,
		0
	},
	{	/* Audio Streaming alternate setting 1: PCM streaming */
		USB_DT_INTERFACE_SIZE,
		USB_DT_INTERFACE,
		AUDIO_STREAM_INTERFACE,
		1,
		1,
		USB_CLASS_AUDIO,
		UAC_SUBCLASS_AUDIOSTREAMING,
		0,
		0,
		&endpdesc_full[1],
		(unsigned char *)audio_streaming_descriptors,
		sizeof(audio_streaming_descriptors)
	},
	{	/* Vita Link input: vendor-specific, one OUT endpoint */
		USB_DT_INTERFACE_SIZE,
		USB_DT_INTERFACE,
		VITALINK_INPUT_INTERFACE,
		0,
		1,
		0xFF,				/* bInterfaceClass: vendor specific */
		'V',				/* bInterfaceSubClass: Vita Link */
		'L',				/* bInterfaceProtocol */
		0,
		&endpdesc_full[2],
		NULL,
		0
	},
	{	/* Vita Link mirror: alternate setting 1 of the same vendor interface */
		USB_DT_INTERFACE_SIZE,
		USB_DT_INTERFACE,
		VITALINK_INPUT_INTERFACE,
		VL_MIRROR_ALTERNATE,
		1,
		0xFF,
		'V',
		'L',
		0,
		&endpdesc_full[3],
		NULL,
		0
	},
	{
		0
	}
};

/* Full-Speed settings */
static
struct SceUdcdInterfaceSettings settings_full[5] = {
	{&interdesc_full[0], 0, 1},
	{&interdesc_full[1], 0, 1},
	{&interdesc_full[2], 0, 1},
	{&interdesc_full[3], 0, 2},
	{&interdesc_full[5], 0, VL_MIRROR_SETTINGS},	/* Vita Link input (+ mirror alternate) */
};

/* Full-Speed configuration descriptor */
static
struct SceUdcdConfigDescriptor confdesc_full = {
	USB_DT_CONFIG_SIZE,
	USB_DT_CONFIG,
	UAC_CONFIG_DESCRIPTOR_LENGTH,	/* wTotalLength; UVC IAD added by hook */
	5,			/* bNumInterfaces (4 stock + Vita Link input) */
	1,			/* bConfigurationValue */
	0,			/* iConfiguration */
	0x80,			/* bmAttributes */
	250,			/* bMaxPower */
	&settings_full[0],
	interface_association_descriptor,
	sizeof(interface_association_descriptor)
};

/* Full-Speed configuration */
static
struct SceUdcdConfiguration config_full = {
	&confdesc_full,
	&settings_full[0],
	&interdesc_full[0],
	&endpdesc_full[0]
};
