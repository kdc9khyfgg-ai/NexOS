# Audio AC'97

`ac97.rs` contains the Intel ICH AC'97 audio island. It validates/builds Buffer Descriptor Lists and the `driver` module initializes PCM output, submits interleaved signed 16-bit stereo at the codec's reset rate (48 kHz), polls completion, and stops the bus-master engine.

The platform must enable PCI I/O decoding and bus mastering, provide the NAMBAR/NABMBAR I/O bases, and supply callbacks for port I/O plus coherent DMA. The DMA callback must return contiguous memory below 4 GiB because the legacy AC'97 descriptor and BDBAR addresses are 32-bit. NexOS does not yet expose a common DMA or port-I/O service, so the adapter is not connected to hardware startup.

The mock test checks codec-ready handling, ring descriptors, PCM copying, completion, stop, and DMA release. Register and BDL layouts follow Intel's [ICH6 AC'97 programmer reference](https://www.alsa-project.org/files/pub/manuals/intel/30234902_ICH6.pdf#page=28) and [ICH7 register reference](https://www.intel.com.br/content/dam/doc/manual/io-controller-hub-7-hd-audio-ac97-manual.pdf#page=77).
