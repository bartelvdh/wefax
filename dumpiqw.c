#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>
#include <pthread.h>
#include <dirent.h> 
#include <regex.h>
#include <time.h>
#include <sys/wait.h>
#include "sdrplay_api.h"
#include "wav.h"
#include "sdrplay_api_dev.h"

int make_png(char *file_in, char *file_out, int rot);



//////////////// WEFAX ////////
#define D_SAMPLE_RATE 4608000.0
//#define D_SAMPLE_RATE 4608768.0  test to get the wefax start patern straight
#define D_DECIMATION_FACTOR 16
//#define RX_MINUTES 12 
#define TEMP_BUFFER_SIZE 1024 // must be a multiple of 4!!!
#define TEMP_WAV_FILE "wavtemp"
#define WAV_FILE_DIR "/home/pi/Dev2/temp/"
#define SYM_FILE_DIR "/home/pi/Dev2/temp/"
#define PNG_FILE_DIR "/home/pi/Dev2/out/"
#define SCHEDULE_DIR "/home/pi/Dev2/"


///////////// NAVTEX/SITOR-B /////////////
//#define RX_FREQ 490000.0;
//#define D_SAMPLE_RATE 4000000.0
//#define D_DECIMATION_FACTOR 16
//#define RX_MINUTES 10


#define SECONDS_PER_DAY  60*60*24

struct sched_item {
        double  freq;
        char    time[6];
        int     duration;
        char    desc[100];
	int	hour;
	int	min;
	char min_str[3];
	char hour_str[3];
	int	rotation;
};

int wav_sample_rate = (int)(D_SAMPLE_RATE / D_DECIMATION_FACTOR);
int masterInitialised = 0;
int slaveUninitialised = 0;

pthread_mutex_t mutex=PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t in_mutex=PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t out_mutex=PTHREAD_MUTEX_INITIALIZER;

sdrplay_api_DeviceT *chosenDevice = NULL;

WavFile *fp;

short *sample_buffer;
unsigned int s_buffer_size;
int in_idx, out_idx;




void PrepWav(char *filename)
{
    fp = wav_open(filename, WAV_OPEN_WRITE);
    wav_set_format(fp, WAV_FORMAT_PCM);
    wav_set_num_channels(fp, 2);
    wav_set_sample_rate(fp, wav_sample_rate);
    wav_set_sample_size(fp, sizeof(short)); 
}


void StreamACallback(short *xi, short *xq, sdrplay_api_StreamCbParamsT *params, unsigned int numSamples, unsigned int reset, void *cbContext)
{
    unsigned int i; 
    unsigned int next_idx;

    //protect this function, since it can be called multiple times 
    pthread_mutex_lock(&mutex);


    pthread_mutex_lock(&in_mutex);
    next_idx = in_idx+1; 
    pthread_mutex_unlock(&in_mutex);

    next_idx %= s_buffer_size ;

    for (i=0;i<numSamples;i++)
    {
        //if (next_idx == 0) { printf("buffer rotate\n"); };
	sample_buffer[next_idx]=xi[i];
        next_idx++; 
        next_idx %= s_buffer_size ;

        //if (next_idx == 0) { printf("buffer rotate\n"); };
	sample_buffer[next_idx]=xq[i];
        next_idx++; 
        next_idx %= s_buffer_size ;
    }
    if(next_idx == 0)
    {
   	next_idx = s_buffer_size-1;
    }
    else
    {
	next_idx--;
    }

    //protect in_idx as it is also read by the output thread
    pthread_mutex_lock(&in_mutex);
    in_idx = next_idx;  
    pthread_mutex_unlock(&in_mutex);
    
    pthread_mutex_unlock(&mutex);

    return;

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



int captureIQ(char *wav_file, double rx_freq, int rx_minutes)
{
    sdrplay_api_DeviceT devs[6];
    unsigned int ndev;
    int i;
    int c_in_idx;
    float ver = 0.0;
    sdrplay_api_ErrT err;
    sdrplay_api_DeviceParamsT *deviceParams = NULL;
    sdrplay_api_CallbackFnsT cbFns;
    sdrplay_api_RxChannelParamsT *chParams;
    //short *temp_buffer;
    unsigned int byte_count = 0;
    unsigned int num_samples;
    int num_bytes_to_be_collected;

    int reqTuner = 0;
    int master_slave = 0;

    unsigned int chosenIdx = 0;
    unsigned int from,to,num_bytes;

    char temp_wav_file[100];


    s_buffer_size = wav_sample_rate*2*8;   // *2 for I and Q; *5 for 5 seconds of buffer; s_buffer_size must be a multiple of 2
    sample_buffer = malloc(s_buffer_size*sizeof(short)); 

    
    num_bytes_to_be_collected = wav_sample_rate* rx_minutes *2*sizeof(short);  // *2 for I and Q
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
        printf("MaxDevs=%d NumDevs=%d\n", sizeof(devs) / sizeof(sdrplay_api_DeviceT), ndev);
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
		/*
        	printf("sizeof(short) = %d\n", sizeof(short));
        	printf("devParams->fsFreq.fsHz: %f \n", deviceParams->devParams->fsFreq.fsHz);
        	printf("devParams->ppm: %f \n", deviceParams->devParams->ppm);
        	printf("devParams->syncUpdate.sampleNum: %d \n", deviceParams->devParams->syncUpdate.sampleNum);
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
        	printf("rxChannelA->ctrlParams.dcOffset.DCenable: %d \n", (int)deviceParams->rxChannelA->ctrlParams.dcOffset.DCenable);
        	printf("rxChannelA->ctrlParams.dcOffset.IQenable: %d \n", (int)deviceParams->rxChannelA->ctrlParams.dcOffset.IQenable);
        	printf("rxChannelA->ctrlParams.decimation.enable: %d \n", (int)deviceParams->rxChannelA->ctrlParams.decimation.enable);
        	printf("rxChannelA->ctrlParams.decimation.decimationFactor: %d \n", (int)deviceParams->rxChannelA->ctrlParams.decimation.decimationFactor);
        	printf("rxChannelA->ctrlParams.decimation.wideBandSignal: %d \n", (int)deviceParams->rxChannelA->ctrlParams.decimation.wideBandSignal);

        	printf("rxChannelA->ctrlParams.agc.enable: %d \n", (int)deviceParams->rxChannelA->ctrlParams.agc.enable);
        	printf("rxChannelA->ctrlParams.adsbMode: %d \n", (int)deviceParams->rxChannelA->ctrlParams.adsbMode);
        	printf("rxChannelA->rspDxTunerParams.hdrBw: %d \n", (int)deviceParams->rxChannelA->rspDxTunerParams.hdrBw);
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

    	    strcpy(temp_wav_file, WAV_FILE_DIR);
    	    strcat(temp_wav_file, TEMP_WAV_FILE);
	    PrepWav(temp_wav_file);

    	    //temp_buffer = malloc(TEMP_BUFFER_SIZE*sizeof(short));
            in_idx  = 1;  // should not be zero!!
	    out_idx = 1; // idem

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


 	    /////// MAIN CONSUMER LOOP ///////
            int go_on=1;
	    while(go_on)
	    {
		usleep(50000);
		//printf("hier out\n");
    		pthread_mutex_lock(&in_mutex);
	  	c_in_idx = in_idx;
    		pthread_mutex_unlock(&in_mutex);


           	while(out_idx != c_in_idx)
	        {
                	from = out_idx+1;
        		from %= s_buffer_size ;
			to = c_in_idx;
			if(from>to)
			{
				to=s_buffer_size-1;
			}
			if ((to-from+1)>TEMP_BUFFER_SIZE) { to = TEMP_BUFFER_SIZE+from-1; };
                        //time to transfer  from from to to
			num_samples=(to-from+1);  //one sample is an I or a Q value
			num_bytes=num_samples*sizeof(short);

			//OPTION1: copy to temp buffer first 
                        //memcpy((void*)temp_buffer,(void*)(&sample_buffer[from]),(size_t)num_bytes);
		        //wav_write(fp, temp_buffer, num_samples/2);

			//OPTION2: pass on to wav_write right away...
			wav_write(fp, (void*)(&sample_buffer[from]), num_samples/2);


			//if ((num_samples%2)==1) 
			//{ 
			//		printf("WARNING:num_samples is not even\n"); 
			//	};


			byte_count += num_bytes;
			//printf("out_bytecount=%u\n",byte_count);
		 	out_idx = to;	
		}		
	        if(byte_count >= num_bytes_to_be_collected)
	        {
	           wav_close(fp);
		   go_on=0;
	        }
	    }




            // Release device (make it available to other applications)
            sdrplay_api_ReleaseDevice(chosenDevice);
        }

UnlockDeviceAndCloseApi:
        // Unlock API
        sdrplay_api_UnlockDeviceApi();

CloseApi:
        // Close API
        sdrplay_api_Close();

    }
   rename(temp_wav_file, wav_file);

    free(sample_buffer);  
    return 0;
}



void *wav_to_png(void *prt)
{
   DIR *d;
   struct dirent *dir;
   char f_from[100];
   char f_to_sym[100];
   char f_to_png[100];
   char rotate[2];

   regex_t     regex;
   regmatch_t  pmatch[3];
   pid_t child_pid;

   

   regcomp(&regex,"([A-Za-z0-9_]+)_([0-3])\\.wav",REG_EXTENDED);

   while(1)
   {
      sleep(5);
      printf("checking for wav file in %s\n",WAV_FILE_DIR);

	  d = opendir(WAV_FILE_DIR);
	  if (d) {
	    while ((dir = readdir(d)) != NULL) {
		  if (dir->d_type == DT_REG)
		  {
                    if (regexec(&regex, dir->d_name, 3, pmatch, 0) == 0)
		    {
			// from: wav file
			strcpy(f_from,WAV_FILE_DIR);
			strcat(f_from,dir->d_name);
			//to intermediate stage: .sym file
			strcpy(f_to_sym, SYM_FILE_DIR);
			strncat(f_to_sym, dir->d_name+pmatch[1].rm_so, pmatch[1].rm_eo - pmatch[1].rm_so);
 			strcat(f_to_sym,".sym");
			//to final png file
			strcpy(f_to_png, PNG_FILE_DIR);
			strncat(f_to_png, dir->d_name+pmatch[1].rm_so, pmatch[1].rm_eo - pmatch[1].rm_so);
 			strcat(f_to_png,".png");

		     	printf("%s %s %s\n", f_from, f_to_sym, f_to_png);
                        child_pid = fork();
                        if (child_pid == 0)
			{ 
			    execl("/usr/bin/python","/usr/bin/python","wav_to_symb.py",f_from, f_to_sym,(char *)NULL);
			}
			else
			{
 				waitpid(child_pid,(int *)0,0);
				printf("child exit-ed\n");
				remove(f_from);
				strcpy(rotate, "");
				strncat(rotate, dir->d_name+pmatch[2].rm_so, pmatch[2].rm_eo - pmatch[2].rm_so);
				make_png(f_to_sym,f_to_png, (int) atoi(rotate));
				remove(f_to_sym); 
			}
		    }
		  }
	    }
	    closedir(d);
	  }
   }

}



void *scheduler(void *prt)
{
	struct sched_item Schedule[100];
	time_t mytime;
	struct tm * ptm;
	FILE *schedf;

	int seconds_to_event;
 	char filename[100];
 	char sched_file[100];
	int i;
	int min_index,min_value;


	int numitems;

	strcpy(sched_file,SCHEDULE_DIR);
	strcat(sched_file,"schedule");


  	for(;;)
	{
		/* find next broadcast */
		printf("find next broadcas\n");
		schedf = fopen(sched_file,"r");
		numitems=0;
		while(fscanf(schedf,"%lf %s %d %s %d",
			&Schedule[numitems].freq,
			Schedule[numitems].time,
			&Schedule[numitems].duration,
			Schedule[numitems].desc,
			&Schedule[numitems].rotation
			) > 0)
		{
			strcpy(Schedule[numitems].min_str, &(Schedule[numitems].time[3]));
			strncpy(Schedule[numitems].hour_str, Schedule[numitems].time,2);
			Schedule[numitems].hour_str[2]='\0';
			Schedule[numitems].min=atoi(Schedule[numitems].min_str);
			Schedule[numitems].hour=atoi(Schedule[numitems].hour_str);
			numitems++;
		}
		fclose(schedf);

		printf("close schedfile \n");
		i=0;
		min_value = SECONDS_PER_DAY;
		min_index = -1;

		mytime = time ( NULL ); // Get local time in time_t
		ptm = gmtime ( &mytime ); // Find out UTC time
		while( i < numitems )
		{


			seconds_to_event = Schedule[i].hour*3600 + Schedule[i].min*60 - ptm->tm_hour*3600 - ptm->tm_min*60 - ptm->tm_sec + SECONDS_PER_DAY ;
			seconds_to_event %= SECONDS_PER_DAY;
			if(seconds_to_event < min_value)
			{
				min_index = i;
				min_value = seconds_to_event;
			}
			i++;
		}
		i=min_index;
		/* next broadcast found */


		/* wait for next broadcast */
		mytime = time ( NULL ); // Get local time in time_t
		ptm = gmtime ( &mytime ); // Find out UTC time
		seconds_to_event = Schedule[i].hour*3600 + Schedule[i].min*60 - ptm->tm_hour*3600 - ptm->tm_min*60 - ptm->tm_sec + SECONDS_PER_DAY -10;
		seconds_to_event %= SECONDS_PER_DAY;
		printf("seconds to event: %d\n", seconds_to_event);
		sleep(seconds_to_event);
		printf("woke up\n");

		/* capture broadcast */
		mytime = time ( NULL ); 
		ptm = gmtime ( &mytime ); 
		printf("sprintf start\n");
		sprintf(filename,"%s/%s_%02d%02d_%s%s_%d.wav",WAV_FILE_DIR,Schedule[i].desc,ptm->tm_mon+1,ptm->tm_mday,Schedule[i].hour_str,Schedule[i].min_str,Schedule[i].rotation);
		printf("sprintf stop\n");
		printf("start capture now filename = %s\n",filename);
		captureIQ(filename, (double) Schedule[i].freq, Schedule[i].duration*60+40);
		sleep(5);
	}
}


int main(int argc, char *argv[])
{
    //double rx_freq;
    //int rx_minutes;
    pthread_t thread1;
    pthread_t thread2;
    
    if (argc!=1)
 	{
		printf("invalid arguments\n");
		exit(-1);
	}
    



     pthread_create( &thread1, (pthread_attr_t *)NULL, wav_to_png, (void *) NULL ); 
     pthread_create( &thread2, (pthread_attr_t *)NULL, scheduler, (void *) NULL ); 

   for(;;)
   {
	sleep(20);
   }

   return 0;
}

