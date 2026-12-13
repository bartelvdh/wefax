#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <signal.h>
#include <unistd.h>
#include <pthread.h>
#include "sdrplay_api.h"
#include "sdrplay_api_dev.h"
#include "iq_to_symb.h"
#include "symb_to_png.h"

#define D_SAMPLE_RATE 4608000.0
#define D_DECIMATION_FACTOR 16
#define TEMP_BUFFER_SIZE 1024

int wav_sample_rate = (int)(D_SAMPLE_RATE / D_DECIMATION_FACTOR);
int masterInitialised = 0;
int slaveUninitialised = 0;

pthread_mutex_t mutex=PTHREAD_MUTEX_INITIALIZER;

sdrplay_api_DeviceT *chosenDevice = NULL;

short *sample_buffer;
unsigned int s_buffer_size;
uint64_t samples_written;
uint64_t samples_read;
int stream_reset;
volatile sig_atomic_t keep_running = 1;

static void handle_sigint(int signal_number)
{
    (void)signal_number;
    keep_running = 0;
}

void StreamACallback(short *xi, short *xq, sdrplay_api_StreamCbParamsT *params, unsigned int numSamples, unsigned int reset, void *cbContext)
{
    unsigned int i;
    (void)params;
    (void)cbContext;

    pthread_mutex_lock(&mutex);
    for (i = 0; i < numSamples; i++)
    {
        sample_buffer[samples_written % s_buffer_size] = xi[i];
        samples_written++;
        sample_buffer[samples_written % s_buffer_size] = xq[i];
        samples_written++;
    }
    if (reset)
    {
        stream_reset = 1;
        printf("SDR stream reset\n");
    }
    pthread_mutex_unlock(&mutex);
}

void StreamBCallback(short *xi, short *xq, sdrplay_api_StreamCbParamsT *params, unsigned int numSamples, unsigned int reset, void *cbContext)
{
    if (reset)
        printf("sdrplay_api_StreamBCallback: numSamples=%d\n", numSamples);

    // Process stream callback data here - this callback will only be used in dual tuner mode

    return;
}

void EventCallback(sdrplay_api_EventT eventId, sdrplay_api_TunerSelectT tuner, sdrplay_api_EventParamsT *params, void *cbContext)
{
    switch(eventId)
    {
    case sdrplay_api_GainChange:
        printf("sdrplay_api_EventCb: %s, tuner=%s gRdB=%d lnaGRdB=%d systemGain=%.2f\n",
               "sdrplay_api_GainChange", (tuner == sdrplay_api_Tuner_A)? "sdrplay_api_Tuner_A":
               "sdrplay_api_Tuner_B", params->gainParams.gRdB, params->gainParams.lnaGRdB,
               params->gainParams.currGain);
        break;

    case sdrplay_api_PowerOverloadChange:
        printf("sdrplay_api_PowerOverloadChange: tuner=%s powerOverloadChangeType=%s\n",
               (tuner == sdrplay_api_Tuner_A)? "sdrplay_api_Tuner_A": "sdrplay_api_Tuner_B",
               (params->powerOverloadParams.powerOverloadChangeType ==
               sdrplay_api_Overload_Detected)? "sdrplay_api_Overload_Detected":
               "sdrplay_api_Overload_Corrected");
        // Send update message to acknowledge power overload message received
        sdrplay_api_Update(chosenDevice->dev, tuner, sdrplay_api_Update_Ctrl_OverloadMsgAck,sdrplay_api_Update_Ext1_None);

        break;

    case sdrplay_api_RspDuoModeChange:
        printf("sdrplay_api_EventCb: %s, tuner=%s modeChangeType=%s\n",
               "sdrplay_api_RspDuoModeChange", (tuner == sdrplay_api_Tuner_A)?
               "sdrplay_api_Tuner_A": "sdrplay_api_Tuner_B",
               (params->rspDuoModeParams.modeChangeType == sdrplay_api_MasterInitialised)?
               "sdrplay_api_MasterInitialised":
               (params->rspDuoModeParams.modeChangeType == sdrplay_api_SlaveAttached)?
               "sdrplay_api_SlaveAttached":
               (params->rspDuoModeParams.modeChangeType == sdrplay_api_SlaveDetached)?
               "sdrplay_api_SlaveDetached":
               (params->rspDuoModeParams.modeChangeType == sdrplay_api_SlaveInitialised)?
               "sdrplay_api_SlaveInitialised":
               (params->rspDuoModeParams.modeChangeType == sdrplay_api_SlaveUninitialised)?
               "sdrplay_api_SlaveUninitialised":
               (params->rspDuoModeParams.modeChangeType == sdrplay_api_MasterDllDisappeared)?
               "sdrplay_api_MasterDllDisappeared":
               (params->rspDuoModeParams.modeChangeType == sdrplay_api_SlaveDllDisappeared)?
               "sdrplay_api_SlaveDllDisappeared": "unknown type");

        if (params->rspDuoModeParams.modeChangeType == sdrplay_api_MasterInitialised)
        {
            masterInitialised = 1;
        }
        if (params->rspDuoModeParams.modeChangeType == sdrplay_api_SlaveUninitialised)
        {
            slaveUninitialised = 1;
        }
        break;

    case sdrplay_api_DeviceRemoved:
        printf("sdrplay_api_EventCb: %s\n", "sdrplay_api_DeviceRemoved");
        break;

    default:
        printf("sdrplay_api_EventCb: %d, unknown event\n", eventId);
        break;
    }
}



int captureIQ(double rx_freq, const char *output_directory)
{
    sdrplay_api_DeviceT devs[6];
    unsigned int ndev;
    int i;
    float ver = 0.0;
    sdrplay_api_ErrT err;
    sdrplay_api_DeviceParamsT *deviceParams = NULL;
    sdrplay_api_CallbackFnsT cbFns;
    sdrplay_api_RxChannelParamsT *chParams;
    short local_buffer[TEMP_BUFFER_SIZE];
    uint64_t available;
    unsigned int copy_count;
    unsigned int j;
    int buffer_overrun;

    int reqTuner = 0;
    int master_slave = 0;

    unsigned int chosenIdx = 0;
    int result = -1;

    s_buffer_size = (unsigned int)wav_sample_rate * 2 * 8;
    sample_buffer = malloc((size_t)s_buffer_size * sizeof(short));
    if (sample_buffer == NULL)
    {
        perror("Unable to allocate SDR sample ring");
        return -1;
    }
    samples_written = 0;
    samples_read = 0;
    stream_reset = 0;
    printf("requested Tuner%c Mode=%s\n", (reqTuner == 0)? 'A': 'B', (master_slave == 0)?
               "Single_Tuner": "Master/Slave");

    // Open API//////////
    if ((err = sdrplay_api_Open()) != sdrplay_api_Success)
    {
        printf("sdrplay_api_Open failed %s\n", sdrplay_api_GetErrorString(err));
    }
    else
    {
        // Enable debug logging output////////
        //if ((err = sdrplay_api_DebugEnable(NULL, 1)) != sdrplay_api_Success)
        //{
        //    printf("sdrplay_api_DebugEnable failed %s\n", sdrplay_api_GetErrorString(err));
        //}

        // Check API versions match /////////////
        if ((err = sdrplay_api_ApiVersion(&ver)) != sdrplay_api_Success)
        {
            printf("sdrplay_api_ApiVersion failed %s\n", sdrplay_api_GetErrorString(err));
        }
	else
	{
            printf("sdrplay_api_ApiVersion: %f\n", SDRPLAY_API_VERSION);
	}
        if (ver != SDRPLAY_API_VERSION)
        {
            printf("API version don't match (local=%.2f dll=%.2f)\n", SDRPLAY_API_VERSION, ver);
            goto CloseApi;
        }

        // Lock API while device selection is performed /////////////
        sdrplay_api_LockDeviceApi();

        // Fetch list of available devices
        if ((err = sdrplay_api_GetDevices(devs, &ndev, sizeof(devs) /
               sizeof(sdrplay_api_DeviceT))) != sdrplay_api_Success)
        {
            printf("sdrplay_api_GetDevices failed %s\n", sdrplay_api_GetErrorString(err));
            goto UnlockDeviceAndCloseApi;
        }
        printf("MaxDevs=%zu NumDevs=%u\n",
               sizeof(devs) / sizeof(sdrplay_api_DeviceT), ndev);
        if (ndev > 0)
        {
            for (i = 0; i < (int)ndev; i++)
            {
                if (devs[i].hwVer == SDRPLAY_RSPduo_ID)
                    printf("Dev%d: SerNo=%s hwVer=%d tuner=0x%.2x rspDuoMode=0x%.2x\n", i,
                       devs[i].SerNo, devs[i].hwVer , devs[i].tuner, devs[i].rspDuoMode);
                else
                    printf("Dev%d: SerNo=%s hwVer=%d tuner=0x%.2x\n", i, devs[i].SerNo,
                       devs[i].hwVer, devs[i].tuner);
            }

            // Choose device
            {
                // Pick first device of any type
                for (i = 0; i < (int)ndev; i++)
                {
                    chosenIdx = i;
                    break;
                }
            }
            if (i == ndev)
            {
                printf("Couldn't find a suitable device to open - exiting\n");
                goto UnlockDeviceAndCloseApi;
            }
            printf("chosenDevice = %d\n", chosenIdx);
            chosenDevice = &devs[chosenIdx];

            // Select chosen device //////////
            if ((err = sdrplay_api_SelectDevice(chosenDevice)) != sdrplay_api_Success)
            {
                printf("sdrplay_api_SelectDevice failed %s\n", sdrplay_api_GetErrorString(err));
                goto UnlockDeviceAndCloseApi;
            }

            // Unlock API now that device is selected
            sdrplay_api_UnlockDeviceApi();

            // Get Device paramters ///////////////// 
            if ((err = sdrplay_api_GetDeviceParams(chosenDevice->dev, &deviceParams)) !=
               sdrplay_api_Success)
            {
                printf("sdrplay_api_GetDeviceParams failed %s\n",
                      sdrplay_api_GetErrorString(err));
                goto CloseApi;
            }
		else
		{
                printf("sdrplay_api_GetDeviceParams retrieved\n");
		}

            // Check for NULL pointers before changing settings
            if (deviceParams == NULL)
            {
                printf("sdrplay_api_GetDeviceParams returned NULL deviceParams pointer\n");
                goto CloseApi;
            }

            // Configure dev parameters  /////////////////////
            if (deviceParams->devParams != NULL)
            {
              // This will be NULL for slave devices, only the master can change these parameters
                // Only need to update non-default settings
                if (master_slave == 0)
                {
 		    deviceParams->devParams->mode = sdrplay_api_ISOCH; 
 		    //deviceParams->devParams->mode = sdrplay_api_BULK; 
                    deviceParams->devParams->fsFreq.fsHz = D_SAMPLE_RATE ;

        	    deviceParams->devParams->rspDxParams.antennaSel = sdrplay_api_RspDx_ANTENNA_A;

        	    deviceParams->devParams->rspDxParams.rfNotchEnable=1;
        	    deviceParams->devParams->rspDxParams.rfDabNotchEnable=1;

            // Configure tuner parameters (depends on selected Tuner which set of parameters to use)
            chParams = deviceParams->rxChannelA;
            if (chParams != NULL)
            {


                chParams->tunerParams.loMode = sdrplay_api_LO_Auto;
                chParams->tunerParams.rfFreq.rfHz = rx_freq;
                //chParams->tunerParams.bwType = sdrplay_api_BW_0_600;
                chParams->tunerParams.bwType = sdrplay_api_BW_0_200;
                chParams->tunerParams.ifType = sdrplay_api_IF_Zero;
                //chParams->tunerParams.ifType = sdrplay_api_IF_0_450;
                chParams->tunerParams.gain.gRdB = 20;
                //chParams->tunerParams.gain.gRdB = 30;
                chParams->tunerParams.gain.LNAstate = 3; // LNAstate3 = 9dB (gain reduction)
                //chParams->tunerParams.gain.LNAstate = 4; // LNAstate4 = 12dB (gain reduction)
                //chParams->tunerParams.gain.LNAstate = 8; // LNAstate4 = 30dB (gain reduction)
                //chParams->tunerParams.gain.LNAstate = 0; // LNAstate0 = 0dB
        	chParams->ctrlParams.decimation.enable=1;
		chParams->ctrlParams.decimation.decimationFactor=  D_DECIMATION_FACTOR;
                chParams->ctrlParams.dcOffset.DCenable = 1;
                chParams->ctrlParams.dcOffset.IQenable = 1;
                // set AGC
                //chParams->ctrlParams.agc.enable = sdrplay_api_AGC_DISABLE;
                chParams->ctrlParams.agc.enable = sdrplay_api_AGC_5HZ;
            }
            else
            {
                printf("sdrplay_api_GetDeviceParams returned NULL chParams pointer\n");
                goto CloseApi;
            }
        	printf("devParams->fsFreq.fsHz: %f \n", deviceParams->devParams->fsFreq.fsHz);
        	printf("rxChannelA->tunerParams.rfFreq.rfHz: %f \n", deviceParams->rxChannelA->tunerParams.rfFreq.rfHz);
        	printf("sizeof(short) = %zu\n", sizeof(short));
        	printf("devParams->fsFreq.fsHz: %f \n", deviceParams->devParams->fsFreq.fsHz);
        	printf("devParams->ppm: %f \n", deviceParams->devParams->ppm);
        	printf("devParams->syncUpdate.sampleNum: %d \n", deviceParams->devParams->syncUpdate.sampleNum);
        	printf("rxChannelA->ctrlParams.dcOffset.DCenable: %d \n", (int)deviceParams->rxChannelA->ctrlParams.dcOffset.DCenable);
        	printf("rxChannelA->ctrlParams.dcOffset.IQenable: %d \n", (int)deviceParams->rxChannelA->ctrlParams.dcOffset.IQenable);
        	printf("rxChannelA->ctrlParams.decimation.enable: %d \n", (int)deviceParams->rxChannelA->ctrlParams.decimation.enable);
        	printf("rxChannelA->ctrlParams.decimation.decimationFactor: %d \n", (int)deviceParams->rxChannelA->ctrlParams.decimation.decimationFactor);
                printf("Digital output rate: %d samples/s; FIR output rate: 7200 samples/s\n",
                       wav_sample_rate);
        	printf("rxChannelA->rspDxTunerParams.hdrBw: %d \n", (int)deviceParams->rxChannelA->rspDxTunerParams.hdrBw);
		/*
        	printf("devParams->syncUpdate.period: %d \n", deviceParams->devParams->syncUpdate.period);
        	printf("devParams->resetFlags.resetGainUpdate: %d \n", deviceParams->devParams->resetFlags.resetGainUpdate);
        	printf("devParams->resetFlags.resetRfUpdate: %d \n", (int)deviceParams->devParams->resetFlags.resetRfUpdate);
        	printf("devParams->resetFlags.resetFsUpdate: %d \n", (int)deviceParams->devParams->resetFlags.resetFsUpdate);
        	printf("devParams->mode: %d \n", (int)deviceParams->devParams->mode);
        	printf("devParams->samplesPerPkt: %d \n", deviceParams->devParams->samplesPerPkt);
        	printf("devParams->rspDxParams.hdrEnable: %d \n", (int)deviceParams->devParams->rspDxParams.hdrEnable);
        	printf("devParams->rspDxParams.biasTEnable: %d \n", (int)deviceParams->devParams->rspDxParams.biasTEnable);
        	printf("devParams->rspDxParams.antennaSel (0=A;1=B;2=C): %d \n", (int)deviceParams->devParams->rspDxParams.antennaSel);
        	printf("devParams->rspDxParams.rfNotchEnable: %d \n", (int)deviceParams->devParams->rspDxParams.rfNotchEnable);
        	printf("devParams->rspDxParams.rfDabNotchEnable: %d \n", (int)deviceParams->devParams->rspDxParams.rfDabNotchEnable);
        	printf("rxChannelA->tunerParams.bwType: %d \n", (int)deviceParams->rxChannelA->tunerParams.bwType);
        	printf("rxChannelA->tunerParams.ifType: %d \n", (int)deviceParams->rxChannelA->tunerParams.ifType);
        	printf("rxChannelA->tunerParams.loMode: %d \n", (int)deviceParams->rxChannelA->tunerParams.loMode);
        	printf("rxChannelA->tunerParams.gain.gRdB: %d \n", (int)deviceParams->rxChannelA->tunerParams.gain.gRdB);
        	printf("rxChannelA->tunerParams.gain.LNAstate: %d \n", (int)deviceParams->rxChannelA->tunerParams.gain.LNAstate);
        	printf("rxChannelA->tunerParams.gain.syncUpdate: %d \n", (int)deviceParams->rxChannelA->tunerParams.gain.syncUpdate);
        	printf("rxChannelA->tunerParams.gain.minGr: %d \n", (int)deviceParams->rxChannelA->tunerParams.gain.minGr);
        	printf("rxChannelA->tunerParams.gain.gainVals.curr: %f \n", deviceParams->rxChannelA->tunerParams.gain.gainVals.curr);
        	printf("rxChannelA->tunerParams.gain.gainVals.max: %f \n", deviceParams->rxChannelA->tunerParams.gain.gainVals.max);
        	printf("rxChannelA->tunerParams.gain.gainVals.min: %f \n", deviceParams->rxChannelA->tunerParams.gain.gainVals.min);
        	printf("rxChannelA->tunerParams.rfFreq.rfHz: %f \n", deviceParams->rxChannelA->tunerParams.rfFreq.rfHz);
        	printf("rxChannelA->tunerParams.rfFreq.syncUpdate: %d \n", (int)deviceParams->rxChannelA->tunerParams.rfFreq.syncUpdate);
        	printf("rxChannelA->ctrlParams.decimation.wideBandSignal: %d \n", (int)deviceParams->rxChannelA->ctrlParams.decimation.wideBandSignal);

        	printf("rxChannelA->ctrlParams.agc.enable: %d \n", (int)deviceParams->rxChannelA->ctrlParams.agc.enable);
        	printf("rxChannelA->ctrlParams.adsbMode: %d \n", (int)deviceParams->rxChannelA->ctrlParams.adsbMode);
		*/

                }
                else
                {
                    // Can't change Fs in master/slave mode
                printf("unexpected slave device config\n");
                goto CloseApi;
                }
            }


            // Assign callback functions to be passed to sdrplay_api_Init()
            cbFns.StreamACbFn = StreamACallback;
            cbFns.StreamBCbFn = StreamBCallback;
            cbFns.EventCbFn = EventCallback;


	    //////////////////// LET'S START ///////////////////////////////////
            // Now we're ready to start by calling the initialisation function
            // This will configure the device and start streaming
            if ((err = sdrplay_api_Init(chosenDevice->dev, &cbFns, NULL)) != sdrplay_api_Success)
            {
                printf("sdrplay_api_Init failed %s\n", sdrplay_api_GetErrorString(err));
                if (err == sdrplay_api_StartPending) // This can happen if we're starting in master/slave mode as a slave and the master is not yet running
                {
                    while(1)
                    {
                        sleep(1);
                        if (masterInitialised) // Keep polling flag set in event callback until the master is initialised
                        {
                            // Redo call - should succeed this time
                            if ((err = sdrplay_api_Init(chosenDevice->dev, &cbFns, NULL)) != sdrplay_api_Success)
                            {
                                printf("sdrplay_api_Init failed %s\n", sdrplay_api_GetErrorString(err));
                            }
                        printf("Waiting for master to initialise\n");
                            goto CloseApi;
                        }
                    }
                }
                goto CloseApi;
            }

            init_iq_to_symb();
            if (init_symb_stream(output_directory) != 0)
            {
                sdrplay_api_Uninit(chosenDevice->dev);
                sdrplay_api_ReleaseDevice(chosenDevice);
                goto CloseApi;
            }

            while (keep_running)
            {
                pthread_mutex_lock(&mutex);
                available = samples_written - samples_read;
                buffer_overrun = available > s_buffer_size;
                if (buffer_overrun)
                {
                    samples_read = samples_written - s_buffer_size;
                    available = s_buffer_size;
                }
                copy_count = available > TEMP_BUFFER_SIZE ?
                    TEMP_BUFFER_SIZE : (unsigned int)available;
                copy_count -= copy_count % 2;
                for (j = 0; j < copy_count; j++)
                {
                    local_buffer[j] =
                        sample_buffer[(samples_read + j) % s_buffer_size];
                }
                samples_read += copy_count;
                if (stream_reset)
                {
                    stream_reset = 0;
                    buffer_overrun = 1;
                }
                pthread_mutex_unlock(&mutex);

                if (buffer_overrun)
                {
                    fprintf(stderr, "SDR sample discontinuity; resetting fax decoder\n");
                    init_iq_to_symb();
                    if (init_symb_stream(output_directory) != 0)
                    {
                        keep_running = 0;
                        break;
                    }
                }
                for (j = 0; j < copy_count; j += 2)
                {
                    sample_in_1((double)local_buffer[j],
                                (double)local_buffer[j + 1]);
                }
                if (copy_count == 0)
                {
                    usleep(1000);
                }
            }

            sdrplay_api_Uninit(chosenDevice->dev);

            // Release device (make it available to other applications)
            sdrplay_api_ReleaseDevice(chosenDevice);
            result = 0;
            goto CloseApi;
        }

UnlockDeviceAndCloseApi:
        // Unlock API
        sdrplay_api_UnlockDeviceApi();

CloseApi:
        // Close API
        sdrplay_api_Close();

    }

    free(sample_buffer);
    sample_buffer = NULL;
    return result;
}


int main(int argc, char *argv[])
{
    char *end;
    double rx_frequency = 3855000.0;
    const char *output_directory = ".";

    if (argc > 3)
    {
        fprintf(stderr, "Usage: %s [frequency_hz [output_directory]]\n", argv[0]);
        return EXIT_FAILURE;
    }
    if (argc >= 2)
    {
        rx_frequency = strtod(argv[1], &end);
        if (end == argv[1] || *end != '\0' || rx_frequency <= 0.0)
        {
            fprintf(stderr, "Invalid receive frequency: %s\n", argv[1]);
            return EXIT_FAILURE;
        }
    }
    if (argc == 3)
    {
        output_directory = argv[2];
    }

    signal(SIGINT, handle_sigint);
    signal(SIGTERM, handle_sigint);

    return captureIQ(rx_frequency, output_directory) == 0 ?
        EXIT_SUCCESS : EXIT_FAILURE;
}

