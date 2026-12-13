
this code was creating some unfinished code fragments that contained the main 
ideas for a weatherfax decoder. 

Based on SDRPlay SDR radio
The sample rate was well chosen to obtain a convenient rate after decimation. 
Convenient in that it had some relation with the target resolution of the picture files. 
And also convenient to detect the  300Hz and 450Hz pilot tones. 

Nevertheless the code was largely unfinished; 
It took only one github-copilot prompt to produce a working prototype application. Here's that prompt: 


Hello this directory contains a set of files with some unfinished code for weather fax reception. I'd like to see it finished. The code was initially meant to capture radio reception in a file to then decode this file later. I would however prefer code that does continuous capture. So it should listen for a start sequence 300Hz black white for 5 seconds, then sync on the phasing signal, to then capture the image until a stop signal is detected.
The radio signal should be centered to 0Hz in the I&Q samples. It should be decimated down to 7200 samples per second. This 7200 helps to make the start/stop detection easier as 7200 is a mulitple of 300 and 450. There is an unfinished code snippet that does this start stop detection and the syncing with the phasing signal after the start sequence. No scheduled listening should be used, listening should be contunious. The result should be a png with a horizontal resolution of 1800 pixels. The 7200 sample rate provides 3600 samples per horizontal line. Each sample (together with the previous one) shall generate a white or black value, with the use of a quadrature demodulater (delta angles of the complex vector of each IQ sample). Two of these B/W values should be combined to calculate the value of one pixel (black, white or 50% gray). 
Can you make a code proposal. Feel free to be inspired by the code found in this directory.
