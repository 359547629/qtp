/* $Id: of_types.h 72 2012-04-13 13:27:26Z detchart $ */
/*
 * OpenFEC.org AL-FEC Library.
 * (c) Copyright 2009 - 2012 INRIA - All rights reserved
 * Contact: vincent.roca@inria.fr
 *
 * This software is governed by the CeCILL-C license under French law and
 * abiding by the rules of distribution of free software.  You can  use,
 * modify and/ or redistribute the software under the terms of the CeCILL-C
 * license as circulated by CEA, CNRS and INRIA at the following URL
 * "http://www.cecill.info".
 *
 * As a counterpart to the access to the source code and  rights to copy,
 * modify and redistribute granted by the license, users are provided only
 * with a limited warranty  and the software's author,  the holder of the
 * economic rights,  and the successive licensors  have only  limited
 * liability.
 *
 * In this respect, the user's attention is drawn to the risks associated
 * with loading,  using,  modifying and/or developing or reproducing the
 * software by the user in light of its specific status of free software,
 * that may mean  that it is complicated to manipulate,  and  that  also
 * therefore means  that it is reserved for developers  and  experienced
 * professionals having in-depth computer knowledge. Users are therefore
 * encouraged to load and test the software's suitability as regards their
 * requirements in conditions enabling the security of their systems and/or
 * data to be ensured and,  more generally, to use and operate it in the
 * same conditions as regards security.
 *
 * The fact that you are presently reading this means that you have had
 * knowledge of the CeCILL-C license and that you accept its terms.
 */


#ifndef OF_TYPES
#define OF_TYPES

#ifdef __cplusplus
extern "C" {
#endif

#ifndef __cplusplus
#ifndef bool
#define		bool		UINT32
#define		true		1
#define		false		0
#endif
#endif /* !__cplusplus */

#ifdef WIN32
	#define WIN32_LEAN_AND_MEAN
	#include <Windows.h>
	#include <stdlib.h>
	#include <stdio.h>
#else
	#include <sys/types.h>
	#include <stdlib.h>
	#include <stdio.h>
	#include <stdint.h>

	typedef uint8_t			UINT8;
	typedef uint16_t		UINT16;
	typedef uint32_t		UINT32;
	typedef uint64_t		UINT64;

	typedef int8_t			INT8;
	typedef int16_t			INT16;
	typedef int32_t			INT32;
	typedef int64_t			INT64;

#endif


/**
 * gf type is used for Reed-Solomon codecs (over 2^8 and 2^m with m <=8).
 * It reprensents a Galois field element.
 */
typedef unsigned char gf;

#ifdef __cplusplus
}
#endif

#endif //OF_TYPES
