/*
    ZEsarUX  ZX Second-Emulator And Released for UniX
    Copyright (C) 2013 Cesar Hernandez Bano

    This file is part of ZEsarUX.

    ZEsarUX is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    This program is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with this program.  If not, see <http://www.gnu.org/licenses/>.

*/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cpu.h"
#include "timex.h"
#include "debug.h"
#include "contend.h"
#include "mem128.h"
#include "zxvision.h"
#include "tape.h"

#include "chloe.h"
#include "prism.h"
#include "zxuno.h"
#include "tbblue.h"
#include "settings.h"



z80_byte timex_port_f4;
//Para Timex Video modes
z80_bit timex_video_emulation={0};
z80_byte timex_port_ff=0;




//Para poder hacer 512x192 en una parte de la pantalla solamente
int timex_ugly_hack_enabled=0;
int timex_ugly_hack_last_hires=0; //a partir de que coordenada se hace cambio



//Direcciones donde estan cada pagina de rom. 1 pagina de 16 kb
z80_byte *timex_rom_mem_table[1];

//Direcciones donde estan cada pagina de ram home. 3 paginas de 16 kb cada una
z80_byte *timex_home_ram_mem_table[3];

//Direcciones donde estan cada pagina de ram ex
z80_byte *timex_ex_rom_mem_table[8];

//Direcciones donde estan cada pagina de ram dock
z80_byte *timex_dock_rom_mem_table[8];

//Direcciones actuales mapeadas, bloques de 8 kb
z80_byte *timex_memory_paged[8];


//Si real, es 512x192 sin escalado, pero no permite efectos de linea
//Si no, es 512x192 escalado a 256x192 y permite efectos (cambios de modo) en el mismo frame
z80_bit timex_mode_512192_real={1};


//Tipos de memoria mapeadas
//0=rom
//1=home
//2=dock
//3=ex
//Constantes definidas en TIMEX_MEMORY_TYPE_ROM, _HOME, _DOCK, _EX
z80_byte timex_type_memory_paged[8];


//Paginas mapeadas en cada zona de RAM. Se solamente usa en menu debug y breakpoints, no para el core de emulacion
z80_byte debug_timex_paginas_memoria_mapeadas[8];

z80_bit timex_cartridge_inserted={0};


//TS-2068 Megabank: 4 MB of battery-backed RAM as Timex expansion banks
//(github.com/timex-sinclair-projects/TS-2068-Megabank, docs/spec.md).
//Ports FDh (select a register) and FCh (read or write it), decoded from A7-A0.
//Each 8K chunk has an owner (OWN0-7, an expansion bank 1-253, 0 for none) and
//a sub-page (SUB0-7). A chunk owned by one of the board's banks reads and
//writes board RAM: the board pulls /BE, above HOME, EXROM and DOCK.
//Environment, read once:
//  MEGABANK_FILE=path  enables the board and keeps its RAM in that file (the
//                      battery): loaded at start, saved on exit
//  MEGABANK=1          enables the board without a file
//  MEGABANK_BASE       first bank: 1 (default), 65, 129 or 193
//  MEGABANK_SIZE       banks fitted: 8, 16, 32 or 64 (default)
//  MEGABANK_WP=1       the write-protect switch is on

#define MEGABANK_VERSION 1

static void megabank_reset_registers(void);

int megabank_enabled=0;
static int megabank_initialized=0;
static z80_byte *megabank_mem=NULL;
static char megabank_file[1024];
static z80_byte megabank_select;
static z80_byte megabank_own[8];
static z80_byte megabank_sub[8];
static z80_byte megabank_wprot;
static z80_byte megabank_base=1;
static z80_byte megabank_size=64;
static int megabank_wp_switch=0;

static int megabank_env_int(const char *name,int def)
{
	const char *s=getenv(name);
	if (s==NULL || *s==0) return def;
	return atoi(s);
}

void megabank_init(void)
{
	if (megabank_initialized) return;
	megabank_initialized=1;

	const char *file=getenv("MEGABANK_FILE");
	if (file!=NULL && *file) {
		snprintf(megabank_file,sizeof(megabank_file),"%s",file);
		megabank_enabled=1;
	}
	if (megabank_env_int("MEGABANK",0)) megabank_enabled=1;
	if (!megabank_enabled) return;

	int base=megabank_env_int("MEGABANK_BASE",1);
	if (base!=1 && base!=65 && base!=129 && base!=193) {
		debug_printf(VERBOSE_ERR,"MEGABANK_BASE must be 1, 65, 129 or 193, not %d; using 1",base);
		base=1;
	}
	int size=megabank_env_int("MEGABANK_SIZE",64);
	if (size!=8 && size!=16 && size!=32 && size!=64) {
		debug_printf(VERBOSE_ERR,"MEGABANK_SIZE must be 8, 16, 32 or 64, not %d; using 64",size);
		size=64;
	}
	megabank_base=base;
	megabank_size=size;
	megabank_wp_switch=megabank_env_int("MEGABANK_WP",0)!=0;

	megabank_mem=calloc(megabank_size,65536);
	if (megabank_mem==NULL) cpu_panic("Can not allocate memory for the Megabank");

	if (megabank_file[0]) {
		FILE *f=fopen(megabank_file,"rb");
		if (f!=NULL) {
			size_t n=fread(megabank_mem,1,(size_t)megabank_size*65536,f);
			fclose(f);
			debug_printf(VERBOSE_INFO,"Megabank: loaded %ld bytes from %s",(long)n,megabank_file);
		}
	}

	megabank_reset_registers();
	int last=megabank_base+megabank_size-1;
	debug_printf(VERBOSE_INFO,"Megabank: banks %d-%d%s",megabank_base,last>253?253:last,
		megabank_wp_switch?", write-protect switch on":"");
}

//The battery: keep the RAM for the next run
void megabank_save(void)
{
	if (!megabank_enabled || megabank_mem==NULL || !megabank_file[0]) return;
	FILE *f=fopen(megabank_file,"wb");
	if (f==NULL) {
		debug_printf(VERBOSE_ERR,"Megabank: can not write %s",megabank_file);
		return;
	}
	fwrite(megabank_mem,1,(size_t)megabank_size*65536,f);
	fclose(f);
}

//RESET: no chunk owned, SUBn = n, nothing write-protected. The RAM is kept.
static void megabank_reset_registers(void)
{
	int i;
	for (i=0;i<8;i++) {
		megabank_own[i]=0;
		megabank_sub[i]=i;
	}
	megabank_wprot=0;
	megabank_select=0;
}

void megabank_reset(void)
{
	if (!megabank_enabled) return;
	megabank_reset_registers();
	if (MACHINE_IS_TIMEX_TS_TC_2068) timex_set_memory_pages();
}

//Whether the board answers memory cycles in this chunk (pulls /BE)
static int megabank_owns(int chunk)
{
	if (!megabank_enabled) return 0;
	int owner=megabank_own[chunk];
	//FEh and FFh mean none: with BASE 193 only banks 193-253 are usable
	return owner>=megabank_base && owner<megabank_base+megabank_size && owner<=253;
}

int megabank_chunk_writable(int chunk)
{
	return !megabank_wp_switch && !(megabank_wprot & (1<<chunk));
}

int megabank_port(z80_byte port_l)
{
	return megabank_enabled && (port_l==0xFC || port_l==0xFD);
}

void megabank_out(z80_byte port_l,z80_byte value)
{
	if (port_l==0xFD) {
		megabank_select=value;
		return;
	}

	z80_byte reg=megabank_select;
	if (reg<0x08) {
		megabank_own[reg]=value;
		megabank_sub[reg]=reg;
	}
	else if (reg<0x10) megabank_sub[reg-8]=value&7;
	else if (reg==0x10) megabank_wprot=value;
	else return;   //read-only or unused

	timex_set_memory_pages();
}

z80_byte megabank_in(z80_byte port_l)
{
	if (port_l==0xFD) return megabank_select;

	z80_byte reg=megabank_select;
	if (reg<0x08) return megabank_own[reg];
	if (reg<0x10) return megabank_sub[reg-8];
	switch (reg) {
		case 0x10: return megabank_wprot;
		case 0x11: return megabank_wp_switch?1:0;   //bit 1, battery low: never here
		case 0x12: return 0xA5;
		case 0x13: return 0x5A;
		case 0x14: return megabank_base;
		case 0x15: return megabank_size;
		case 0x16: return MEGABANK_VERSION;
	}
	return 0xFF;
}


void timex_set_memory_pages(void)
{
	//timex_port_f4;
	//Cada bit determina si se mapea home(0) o dock/ex
	//timex_port_ff
	//Bit 7:    Selects which bank the horizontal MMU should use. 0=DOCK, 1=EX-ROM.

        z80_byte *puntero_rom=timex_rom_mem_table[0];

        timex_memory_paged[0]=puntero_rom;
        timex_memory_paged[1]=&puntero_rom[8192];

        timex_type_memory_paged[0]=TIMEX_MEMORY_TYPE_ROM;
        timex_type_memory_paged[1]=TIMEX_MEMORY_TYPE_ROM;

        debug_timex_paginas_memoria_mapeadas[0]=0;
        debug_timex_paginas_memoria_mapeadas[1]=0;


	//Por defecto suponemos mapeo:
	//16 kb rom, ram 0, ram 1, ram 2

	int pagina,bloque_8k;

	bloque_8k=2;

	for (pagina=0;pagina<3;pagina++) {

        	z80_byte *puntero_ram=timex_home_ram_mem_table[pagina];

	        timex_memory_paged[bloque_8k]=puntero_ram;
        	timex_type_memory_paged[bloque_8k]=TIMEX_MEMORY_TYPE_HOME;
	        debug_timex_paginas_memoria_mapeadas[bloque_8k]=pagina;
		bloque_8k++;

	        timex_memory_paged[bloque_8k]=&puntero_ram[8192];
        	timex_type_memory_paged[bloque_8k]=TIMEX_MEMORY_TYPE_HOME;
	        debug_timex_paginas_memoria_mapeadas[bloque_8k]=pagina;
		bloque_8k++;

	}


	//Aplicamos segun paginacion TIMEX 280SE
		int bloque_ram;
		z80_byte mascara_puerto_f4=1;

		for (bloque_ram=0;bloque_ram<8;bloque_ram++) {
			//Ver cada bit del puerto f4
			if (timex_port_f4 & mascara_puerto_f4) {
				//Se pagina ex o dock
			        //timex_port_ff
			        //Bit 7:    Selects which bank the horizontal MMU should use. 0=DOCK, 1=EX-ROM.
				z80_byte *puntero_memoria;
				if (timex_port_ff&128) {
					//EX
					puntero_memoria=timex_ex_rom_mem_table[bloque_ram];
					timex_type_memory_paged[bloque_ram]=TIMEX_MEMORY_TYPE_EX;

					//temp
					//printf ("forzamos menu\n");
					//menu_set_menu_abierto(1);


				}
				else {
					//DOCK
					puntero_memoria=timex_dock_rom_mem_table[bloque_ram];
					timex_type_memory_paged[bloque_ram]=TIMEX_MEMORY_TYPE_DOCK;
				}
				timex_memory_paged[bloque_ram]=puntero_memoria;
				debug_timex_paginas_memoria_mapeadas[bloque_ram]=bloque_ram;
			}

			mascara_puerto_f4=mascara_puerto_f4<<1;
		}

	//Megabank: an owned chunk is the board's, whatever F4h and FFh say
	for (bloque_ram=0;bloque_ram<8;bloque_ram++) {
		if (!megabank_owns(bloque_ram)) continue;
		int page=(megabank_own[bloque_ram]-megabank_base)*8+megabank_sub[bloque_ram];
		timex_memory_paged[bloque_ram]=&megabank_mem[page*8192];
		timex_type_memory_paged[bloque_ram]=TIMEX_MEMORY_TYPE_EXPANSION;
		debug_timex_paginas_memoria_mapeadas[bloque_ram]=megabank_own[bloque_ram];
	}

	//printf ("fin timex_set_memory_pages\n");

}


void timex_init_memory_tables(void)
{
	debug_printf (VERBOSE_DEBUG,"Initializing Timex memory pages");

	/*
//Direcciones donde estan cada pagina de rom. 2 paginas de 16 kb
//z80_byte *timex_rom_mem_table[2];

//Direcciones donde estan cada pagina de ram home
//z80_byte *timex_home_ram_mem_table[8];

//Direcciones donde estan cada pagina de ram ex
//z80_byte *timex_ex_rom_mem_table[8];

//Direcciones donde estan cada pagina de ram dock
//z80_byte *timex_dock_rom_mem_table[8];

//Direcciones actuales mapeadas, bloques de 8 kb
	*/

	//memoria_spectrum
	//16 kb rom
	//48 kb home
	//64 kb ex
	//64 kb dock

	megabank_init();

	z80_byte *puntero;
	puntero=memoria_spectrum;

	timex_rom_mem_table[0]=puntero;
	puntero +=16384;

	int i;
	for (i=0;i<3;i++) {
		timex_home_ram_mem_table[i]=puntero;
		puntero +=16384;
	}

	for (i=0;i<8;i++) {
		timex_ex_rom_mem_table[i]=puntero;
		puntero +=8192;
	}

	for (i=0;i<8;i++) {
		timex_dock_rom_mem_table[i]=puntero;
		puntero +=8192;
	}

	//Parece que los 8 kb de rom que se cargan en ex rom[0] tambien estan presentes en rom[1]
	//TS-Pico 16K-EXROM: keep EX segment 1 as its own 8 KB buffer so a 16 KB
	//EXROM (gus-exrom, code at $2000-$3FFF) maps real bytes. rom_load()
	//mirrors seg0 into seg1 for stock 8 KB EXROM images, preserving the
	//original mirror behavior for non-TS-Pico ROMs.
	//timex_ex_rom_mem_table[1]=timex_ex_rom_mem_table[0];
	//temp
	//timex_ex_rom_mem_table[2]=timex_ex_rom_mem_table[0];
	//timex_ex_rom_mem_table[3]=timex_ex_rom_mem_table[0];
	//timex_ex_rom_mem_table[4]=timex_ex_rom_mem_table[0];
	//timex_ex_rom_mem_table[5]=timex_ex_rom_mem_table[0];
	//timex_ex_rom_mem_table[6]=timex_ex_rom_mem_table[0];
	//timex_ex_rom_mem_table[7]=timex_ex_rom_mem_table[0];

	//prueba
	//timex_dock_rom_mem_table[0]=timex_ex_rom_mem_table[0];


}


//What is in the dock: a plain cartridge (in the machine's own memory), a PicoCart
//or a TS-Pico dock slot.

//TS-Pico dock slots: 512 KB of SRAM as eight 64 KB images, numbered in 32 KB
//pages. SAVE "tpi:dock" CODE 1,page puts one in the dock bank, where it is RAM;
//any other setting takes the TS-Pico off the dock (its flash isn't modelled).
static z80_byte *tspico_sram=NULL;
static int tspico_page=-1;

//PicoCart banked carts: a .dck with blocks for banks 1, 2... straight after bank 0.
//Writing B0h+n to FFFFh in the dock selects bank n, and isn't stored. Other values,
//and banks the file hasn't got, are ordinary writes. A reset leaves the bank alone.
#define PICOCART_MAX_BANKS 6
static z80_byte *picocart_mem=NULL;
static z80_byte picocart_ram[PICOCART_MAX_BANKS];   //bit n: chunk n is RAM
static int picocart_banks=0;                        //0: no PicoCart
static int picocart_now=0;

static void timex_map_dock(void)
{
	int i;
	z80_byte *base=timex_ex_rom_mem_table[0]+65536;

	if (tspico_page>=0) base=tspico_sram+tspico_page*32768;
	else if (picocart_banks) base=picocart_mem+picocart_now*65536;

	for (i=0;i<8;i++) timex_dock_rom_mem_table[i]=base+i*8192;
	timex_set_memory_pages();
}

void timex_tspico_dock(int mem,int page)
{
	tspico_page=-1;

	if (mem==1 && page>=0 && page<15) {
		if (tspico_sram==NULL) tspico_sram=calloc(16,32768);
		if (tspico_sram==NULL) cpu_panic("Cannot allocate TS-Pico SRAM");
		tspico_page=page;
	}

	timex_map_dock();
}

//A write to a chunk that is paged to the dock. Returns 1 if the memory takes it
int timex_dock_write(z80_int dir,z80_byte valor)
{
	if (tspico_page>=0) return 1;
	if (!picocart_banks) return dir>=16384;     //plain cartridge: as it always was

	if (dir==0xFFFF && picocart_banks>1 && (valor&0xF0)==0xB0 && (valor&15)<picocart_banks) {
		picocart_now=valor&15;
		timex_map_dock();
		return 0;
	}

	return (picocart_ram[picocart_now]>>(dir>>13))&1;
}


//Inicializar cartucho con 255
void timex_empty_dock_space(void)
{

	debug_printf(VERBOSE_INFO,"Emptying timex dock memory");

	int i;

	z80_byte *puntero;

	//Back to the machine's own dock memory
	tspico_page=-1;
	picocart_banks=picocart_now=0;
	timex_map_dock();

	puntero=timex_dock_rom_mem_table[0];

	for (i=0;i<65536;i++) {
		*puntero=255;
		puntero++;
	}

	timex_cartridge_inserted.v=0;
}


void timex_insert_dck_cartridge(char *filename)
{

	debug_printf(VERBOSE_INFO,"Inserting timex dock cartridge %s",filename);

        FILE *ptr_cartridge;
        ptr_cartridge=fopen(filename,"rb");

        if (!ptr_cartridge) {
		debug_printf (VERBOSE_ERR,"Unable to open cartridge file %s",filename);
                return;
        }

	if (picocart_mem==NULL) picocart_mem=malloc(PICOCART_MAX_BANKS*65536);
	if (picocart_mem==NULL) cpu_panic("Cannot allocate cartridge memory");

	timex_empty_dock_space();
	memset(picocart_mem,255,PICOCART_MAX_BANKS*65536);
	memset(picocart_ram,0,sizeof(picocart_ram));

	//Each block is a bank number, 8 flags (bit 0: RAM, bit 1: 8 KB of data follows)
	//and the data. Blocks before bank 0 (EXROM, HOME) are skipped
	z80_byte header[9];
	int banks=0;
	char *error=NULL;

	while (error==NULL && fread(header,1,9,ptr_cartridge)==9) {
		int ours=(header[0]==banks);
		int bloque;

		if (banks && !ours) break;
		if (ours && banks==PICOCART_MAX_BANKS) {
			error="more than 6 banks";
			break;
		}

		for (bloque=0;bloque<8 && error==NULL;bloque++) {
			z80_byte flags=header[1+bloque];
			if (flags>3) {
				error="unknown type of 8 KB block";
				break;
			}
			if (ours && (flags&1)) picocart_ram[banks]|=1<<bloque;
			if (!(flags&2)) continue;
			if (!ours) fseek(ptr_cartridge,8192,SEEK_CUR);
			//A plain cartridge may be cut short, as it always could
			else if (fread(picocart_mem+banks*65536+bloque*8192,1,8192,ptr_cartridge)!=8192 && banks) error="file cut short";
		}

		if (ours) banks++;
	}

	fclose(ptr_cartridge);

	if (error==NULL && banks==0) error="no dock bank";
	if (error!=NULL) {
		debug_printf (VERBOSE_ERR,"DCK not supported: %s",error);
		return;
	}

	debug_printf (VERBOSE_INFO,"Cartridge with %d bank(s)",banks);

	if (banks>1 || picocart_ram[0]) {
		picocart_banks=banks;
		timex_map_dock();
	}
	else memcpy(timex_dock_rom_mem_table[0],picocart_mem,65536);


        if (noautoload.v==0) {
                debug_printf (VERBOSE_INFO,"Reset cpu due to autoload");
                reset_cpu();
        }

	timex_cartridge_inserted.v=1;

}

/*
With the Timex hi res display, the border color is the same as the paper color in the second CLUT. Bits 3-5 of port FF set the ink, paper, and border values to the following ULAplus palette registers:
BITS INK PAPER BORDER
000 24 31 31 001 25 30 30
010 26 29 29
011 27 28 28
100 28 27 27
101 29 26 26
110 30 25 25
111 31 24 24

*/


//Retorna color tinta (sin brillo) para modo timex 6
int get_timex_ink_mode6_color(void)
{
        z80_byte col6=(timex_port_ff>>3)&7;
        return col6;
}


//Retorna color paper (sin brillo) para modo timex 6
int get_timex_paper_mode6_color(void)
{
        z80_byte col6=7-get_timex_ink_mode6_color();
        return col6;
}


//Retorna color border (con brillo)
int get_timex_border_mode6_color(void)
{

        return (7-get_timex_ink_mode6_color() )+8;
}



int timex_si_modo_512(void)
{
    //Si es modo timex 512x192, llamar a otra funcion
        if (MACHINE_IS_SPECTRUM) {
                z80_byte timex_video_mode=timex_port_ff&7;
                if (timex_video_emulation.v) {
                        if (timex_video_mode==4 || timex_video_mode==6) {
				return 1;
                        }
                }
        }

	return 0;
}



int timex_si_modo_512_y_zoom_par(void)
{
	if (timex_si_modo_512() ) {
		if ( (zoom_x&1)==0) return 1;
	}


	return 0;

}

int timex_si_modo_shadow(void)
{
     z80_byte timex_video_mode=timex_port_ff&7;

        if (timex_video_emulation.v) {
                //Modos de video Timex
                /*
000 - Video data at address 16384 and 8x8 color attributes at address 22528 (like on ordinary Spectrum);

001 - Video data at address 24576 and 8x8 color attributes at address 30720;

010 - Multicolor mode: video data at address 16384 and 8x1 color attributes at address 24576;

110 - Extended resolution: without color attributes, even columns of video data are taken from address 16384, and odd columns of video data are taken fr
om address 24576
                */

                if (timex_video_mode==1) return 1;

        }

        return 0;

}


int timex_si_modo_8x1(void)
{
     z80_byte timex_video_mode=timex_port_ff&7;

        if (timex_video_emulation.v) {
                //Modos de video Timex
                /*
000 - Video data at address 16384 and 8x8 color attributes at address 22528 (like on ordinary Spectrum);

001 - Video data at address 24576 and 8x8 color attributes at address 30720;

010 - Multicolor mode: video data at address 16384 and 8x1 color attributes at address 24576;

110 - Extended resolution: without color attributes, even columns of video data are taken from address 16384, and odd columns of video data are taken fr
om address 24576
                */

                if (timex_video_mode==2) return 1;

        }

        return 0;

}


void set_timex_port_ff(z80_byte value)
{
	if (timex_video_emulation.v) {

		if ( (timex_port_ff&7)!=(value&7)) {
	                char mensaje[200];

			if ((value&7)==0) sprintf (mensaje,"Setting Timex Video Mode 0 (standard screen 0)");
			else if ((value&7)==1) sprintf (mensaje,"Setting Timex Video Mode 1 (standard screen 1)");
			else if ((value&7)==2) sprintf (mensaje,"Setting Timex Video Mode 2 (hires colour 8x1)");
			else if ((value&7)==6) {
				if ( (zoom_x&1)==0 && timex_mode_512192_real.v) {
					sprintf (mensaje,"Setting Timex Video Mode 6 (512x192 monochrome)");
				}

				else if (MACHINE_IS_PRISM || MACHINE_IS_TBBLUE) {
					sprintf (mensaje,"Setting Timex Video Mode 6 (512x192 monochrome)");
                                }

				else {
					sprintf (mensaje,"Timex Video Mode 6 (512x192 monochrome) needs Timex Real 512x192 setting enabled and horizontal zoom even. Reducing to 256x192");
				}
			}
                        else sprintf (mensaje,"Setting Unknown Timex Video Mode %d",value);

                	screen_print_splash_text_center_no_if_previous(ESTILO_GUI_TINTA_NORMAL,ESTILO_GUI_PAPEL_NORMAL,mensaje);
		}

        	if ((value&7)==6) {
                        //Indicar que se ha puesto modo timex en alguna parte del frame
	                //timex_ugly_hack_last_hires=t_estados/screen_testados_linea;
        	        //printf ("estableciendo modo timex en y: %d\n",timex_ugly_hack_last_hires);
        	}


		z80_byte last_timex_port_ff=timex_port_ff;
		timex_port_ff=value;
		//Color del border en modo timex hi-res sale de aqui
		//Aunque con esto avisamos que el color del border en modo 512x192 se puede haber modificado
		modificado_border.v=1;
		if (last_timex_port_ff!=timex_port_ff) clear_putpixel_cache(); //porque se puede cambiar de modo, borrar la putpixel cache

		if (MACHINE_IS_CHLOE_280SE) chloe_set_memory_pages();
		if (MACHINE_IS_PRISM) prism_set_memory_pages();
		if (MACHINE_IS_TIMEX_TS_TC_2068) timex_set_memory_pages();
		if (is_zxuno_chloe_mmu() ) zxuno_set_memory_pages();
		if (MACHINE_IS_TBBLUE) {
			//Sincronizar los 5 bits bajos a registro tbblue

			/*
			(W) 0x69 (105) => DISPLAY CONTROL 1 REGISTER

			Bit	Function
			7	Enable the Layer 2 (alias for Layer 2 Access Port ($123B) bit 1)
			6	Enable ULA shadow (bank 7) display (alias for Memory Paging Control ($7FFD) bit 3)
			5-0	alias for Timex Sinclair Video Mode Control ($xxFF) bits 5:0

			*/
			tbblue_registers[105] &= (128+64);
			tbblue_registers[105] |= (value&63);



		}

	}

}

// ---------------------------------------------------------------------------
// SMUG/Michaud video digitizer (1987), legacy port 00h: a virtual board.
//
// The 1987 board sampled one column per video field. This model runs the same
// timing from a still picture so the original software (Videotex, Eye By
// Night) can be tested unmodified. See DIGITIZER.md and the ts2068-video-
// digitizer repository (SPEC.md, HARDWARE.md section 3).
//
//  OUT 00h  bits 0-2  threshold code into the comparator ladder
//           bit 3     timer run (1) / reset (0); 0->1 starts a capture
//  IN  00h  bit 0     strobe, active low: low for the first DIGITIZER_STROBE_US
//                     of every line and for the whole of field lines 0-2 (vsync)
//           bit 1     sample: 1 = brighter than threshold[code] (paper/white)
//
// Environment:
//  DIGITIZER_IMAGE    8-bit PGM (P5) file, or bars / ramp / vramp / checker
//  DIGITIZER_LEVELS   asc (default, Videotex order) / desc (Eye By Night order)
//                     / swap (33K and 6.8K resistors exchanged)
//  DIGITIZER_BRIGHT   brightness offset added to the picture, -255..255
//  DIGITIZER_SKIP     field after the bit-3 reset that samples the left edge of
//                     active video (default 96: Videotex's first column)
//  DIGITIZER_STRETCH  active-line samples (of 720) per field (default 2.8125)
//  DIGITIZER_TOP      first field line of the picture (default 55: Videotex's
//                     first screen row)
//  DIGITIZER_LINES    field lines the picture spans (default 192)
//
// With the defaults a 256x192 picture comes through Videotex pixel for pixel.
// Eye By Night's own framing constants (100 fields, delay 150) show it 5
// columns further right and about 10 lines higher, as on the real board.
//  DIGITIZER_STROBE_US  line strobe width in us (default 11)
//  DIGITIZER_LOG=1    print each OUT and capture start to stderr
// ---------------------------------------------------------------------------

#define DIG_W 720
#define DIG_H 240
#define DIG_CLOCK_HZ 3528000.0        //TS2068 CPU clock
#define DIG_LINE_US 63.5555556        //NTSC line
#define DIG_FIELD_LINES 262
#define DIG_VSYNC_LINES 3

z80_64bit digitizer_frame_base_tstates=0;  //advanced by the core at each frame wrap

static int digitizer_initialized=0;
static int digitizer_enabled=0;
static int digitizer_log=0;
static z80_byte *digitizer_luma=NULL;      //the picture at its own size, digitizer_w x digitizer_h
static int digitizer_w=DIG_W, digitizer_h=DIG_H;
static int digitizer_thr[8];
static int digitizer_skip=96;
static double digitizer_stretch=2.8125;
static int digitizer_top=55;
static int digitizer_lines=192;
static double digitizer_strobe_us=11.0;
static z80_byte digitizer_code=0;
static int digitizer_running=0;
static z80_64bit digitizer_reset_field=0;

static double digitizer_env_double(const char *name,double def)
{
	const char *s=getenv(name);
	if (s==NULL || *s==0) return def;
	return atof(s);
}

static int digitizer_pgm_token(FILE *f)
{
	int c,v=0;
	do {
		c=fgetc(f);
		if (c=='#') { while (c!='\n' && c!=EOF) c=fgetc(f); }
	} while (c==' ' || c=='\t' || c=='\r' || c=='\n' || c=='#');
	if (c<'0' || c>'9') return -1;
	while (c>='0' && c<='9') { v=v*10+(c-'0'); c=fgetc(f); }
	return v;
}

static int digitizer_load_pgm(const char *file)
{
	FILE *f=fopen(file,"rb");
	if (f==NULL) { fprintf(stderr,"digitizer: cannot open %s\n",file); return 0; }
	if (fgetc(f)!='P' || fgetc(f)!='5') { fprintf(stderr,"digitizer: %s is not a binary PGM (P5)\n",file); fclose(f); return 0; }
	int w=digitizer_pgm_token(f), h=digitizer_pgm_token(f), maxv=digitizer_pgm_token(f);
	if (w<=0 || h<=0 || maxv<=0 || maxv>255) { fprintf(stderr,"digitizer: %s: need an 8-bit PGM\n",file); fclose(f); return 0; }
	z80_byte *src=malloc((size_t)w*h);
	if (src==NULL || fread(src,1,(size_t)w*h,f)!=(size_t)w*h) { fprintf(stderr,"digitizer: %s is short\n",file); free(src); fclose(f); return 0; }
	fclose(f);
	size_t i;
	for (i=0;i<(size_t)w*h;i++) src[i]=(z80_byte)(src[i]*255/maxv);
	digitizer_luma=src;
	digitizer_w=w;
	digitizer_h=h;
	fprintf(stderr,"digitizer: loaded %s (%dx%d)\n",file,w,h);
	return 1;
}

static void digitizer_builtin(const char *name)
{
	int x,y;
	for (y=0;y<DIG_H;y++) for (x=0;x<DIG_W;x++) {
		int v;
		if (!strcmp(name,"ramp")) v=x*255/(DIG_W-1);
		else if (!strcmp(name,"vramp")) v=y*255/(DIG_H-1);
		else if (!strcmp(name,"checker")) v=(((x/90)+(y/30))&1)?255:0;
		else v=(x*8/DIG_W)*255/7;            //bars: 8 vertical bars, black to white
		digitizer_luma[y*DIG_W+x]=(z80_byte)v;
	}
	fprintf(stderr,"digitizer: built-in picture %s\n",name);
}

static void digitizer_init(void)
{
	if (digitizer_initialized) return;
	digitizer_initialized=1;

	const char *img=getenv("DIGITIZER_IMAGE");
	if (img==NULL || *img==0) return;

	if (!strcmp(img,"bars") || !strcmp(img,"ramp") || !strcmp(img,"vramp") || !strcmp(img,"checker")) {
		digitizer_luma=malloc(DIG_W*DIG_H);
		if (digitizer_luma==NULL) return;
		digitizer_builtin(img);
	}
	else if (!digitizer_load_pgm(img)) return;

	int bright=(int)digitizer_env_double("DIGITIZER_BRIGHT",0);
	if (bright) {
		int i;
		for (i=0;i<digitizer_w*digitizer_h;i++) {
			int v=digitizer_luma[i]+bright;
			digitizer_luma[i]=(z80_byte)(v<0?0:(v>255?255:v));
		}
	}

	//Ascending ladder: a higher code is a higher reference, so fewer pixels read white
	int asc[8],c;
	for (c=0;c<8;c++) asc[c]=16+c*32;
	const char *lv=getenv("DIGITIZER_LEVELS");
	for (c=0;c<8;c++) {
		if (lv!=NULL && !strcmp(lv,"desc")) digitizer_thr[c]=asc[7-c];
		else if (lv!=NULL && !strcmp(lv,"swap")) digitizer_thr[c]=asc[((c&1)<<2)|(c&2)|((c>>2)&1)];
		else digitizer_thr[c]=asc[c];
	}

	digitizer_skip=(int)digitizer_env_double("DIGITIZER_SKIP",96);
	digitizer_stretch=digitizer_env_double("DIGITIZER_STRETCH",720.0/256.0);
	digitizer_top=(int)digitizer_env_double("DIGITIZER_TOP",55);
	digitizer_lines=(int)digitizer_env_double("DIGITIZER_LINES",192);
	digitizer_strobe_us=digitizer_env_double("DIGITIZER_STROBE_US",11.0);
	digitizer_log=(int)digitizer_env_double("DIGITIZER_LOG",0);
	if (digitizer_lines<1) digitizer_lines=1;

	digitizer_enabled=1;
	fprintf(stderr,"digitizer: legacy board on port 00h, levels %s, skip %d, stretch %.4f\n",
		lv?lv:"asc",digitizer_skip,digitizer_stretch);
}

int digitizer_port(z80_byte port_l)
{
	if (!digitizer_initialized) digitizer_init();
	return digitizer_enabled && port_l==0x00;
}

//Where the virtual camera is now: field number, line in field, microseconds into the line
static void digitizer_now(z80_64bit *field,int *line,double *in_line)
{
	double us=(double)(digitizer_frame_base_tstates+t_estados)*1e6/DIG_CLOCK_HZ;
	double field_us=DIG_LINE_US*DIG_FIELD_LINES;
	z80_64bit f=(z80_64bit)(us/field_us);
	double phase=us-(double)f*field_us;
	int l=(int)(phase/DIG_LINE_US);
	if (l>=DIG_FIELD_LINES) l=DIG_FIELD_LINES-1;
	*field=f;
	*line=l;
	*in_line=phase-l*DIG_LINE_US;
}

void digitizer_out(z80_byte value)
{
	z80_64bit field; int line; double in_line;
	digitizer_now(&field,&line,&in_line);
	int run=(value&8)?1:0;
	if (run && !digitizer_running) {
		digitizer_reset_field=field;
		if (digitizer_log) fprintf(stderr,"digitizer: capture start, code %d (field %lld line %d)\n",value&7,(long long)field,line);
	}
	digitizer_running=run;
	if (digitizer_log && (value&7)!=digitizer_code) fprintf(stderr,"digitizer: code %d\n",value&7);
	digitizer_code=value&7;
}

z80_byte digitizer_in(void)
{
	z80_64bit field; int line; double in_line;
	digitizer_now(&field,&line,&in_line);

	int strobe_low=(line<DIG_VSYNC_LINES) || (in_line<digitizer_strobe_us);

	int bright=0;
	//The picture fills field lines DIGITIZER_TOP.. +DIGITIZER_LINES and the 720-sample active line
	int row=(line-digitizer_top)*digitizer_h/digitizer_lines;
	if (line>=digitizer_top && row<digitizer_h) {
		z80_64bit since=digitizer_running?(field-digitizer_reset_field):0;
		double x=(double)(since-digitizer_skip)*digitizer_stretch;
		if (x>=0 && x<DIG_W) bright=digitizer_luma[row*digitizer_w+(int)(x*digitizer_w/DIG_W)]>digitizer_thr[digitizer_code];
	}

	return 0xFC | (bright?2:0) | (strobe_low?0:1);
}
