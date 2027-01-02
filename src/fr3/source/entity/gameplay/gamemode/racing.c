/* \fr3\source\entity\gameplay\gamemode\racing.c (name ours, after FR2's functions): a normal race, with or without boosts. Names are
   FR2's where it has them. Original range 0x4f3e90-0x4f44cf. */

#include <string.h>
#include <entity.h>
#include <ent_data.h>
#include <as_spch.h>
#include <flag582ab0.h>
#include <gameflow.h>
#include <gametype.h>
#include <snd_init.h>
#include <gp_misc.h>
#include <model.h>
#include <huditems.h>
#include <game.h>
#include <hud.h>
#include <obj438.h>
#include <dr_funcs.h>
#include <gameplay.h>
#include <gf_funcs.h>
#include <controls.h>
#include <anysound.h>

#define MAXIMUM_PLAYERS 2
#define NUMBER_OF_BOOSTS 2
#define BOOST_TIME 7.0f
#define BOOST_POWER 2.0f

#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define CLAMP(x, min, max) ((x) < (min) ? (min) : (x) > (max) ? (max) : (x))

typedef struct
{
	int boost;
	int new_boosts[MAXIMUM_PLAYERS];			/* the player was just given his boosts back */
	int player_finished[MAXIMUM_PLAYERS];
	int number_of_laps;
	int number_of_players;
	int number_of_cars;
	float new_boosts_time[MAXIMUM_PLAYERS];
	float boost_remaining[MAXIMUM_PLAYERS];
	int boost_holding[MAXIMUM_PLAYERS];
	ENTITY *winner;
	ENTITY *player_entity[MAXIMUM_PLAYERS];
} RACING_DATA;

extern float rigid_body_delta_time;							/* the physics time step */

void racing_per_lap(ENTITY *sender);
void racing_end_race(void);
void racing_start_boost(ENTITY *car_en);
void racing_use_boost(ENTITY *car_en);
void racing_stop_boost(ENTITY *car_en);
void racing_update_boost(ENTITY *car_en);
void racing_generate_results(void);
void racing_overlay(ENTITY *car_en, int player);

RACING_DATA racing_data;

/* initialise_racing_gameplay */
// FUNCTION: 0x4f3e90
void initialise_racing(int boost)
{
	int loop;

	memset(&racing_data, 0, sizeof(racing_data));
	racing_data.boost = boost;
	racing_data.number_of_laps = get_gameflow_number_of_laps();
	racing_data.number_of_players = get_gameflow_number_of_players();
	racing_data.number_of_cars = get_gameflow_number_of_cars();

	for (loop = 0; loop < racing_data.number_of_players; loop++)
		racing_data.player_entity[loop] = gameplay_get_player(loop);

	if (boost)
	{
		for (loop = 0; loop < MAXIMUM_PLAYERS; loop++)
			racing_data.boost_remaining[loop] = NUMBER_OF_BOOSTS * BOOST_TIME;
		set_boost_start_function(racing_start_boost);
		set_boost_use_function(racing_use_boost);
		set_boost_stop_function(racing_stop_boost);
		gameplay_set_cars_number_of_boosts(NUMBER_OF_BOOSTS);
	}
	set_gameplay_per_lap_function_ptr(racing_per_lap);
	set_gameplay_end_race_function_ptr(racing_end_race);
	set_hud_gameplay_function_ptr(racing_overlay);
}

// FUNCTION: 0x4f3f40
void deinitialise_racing_gameplay(void)
{
	set_all_gameplay_function_ptrs_to_null();
	set_boost_start_function(NULL);
	set_boost_use_function(NULL);
	set_boost_stop_function(NULL);
}

// FUNCTION: 0x4f3f50
void racing_per_lap(ENTITY *sender)
{
	ENTITY *driver = fn_get_entity_parent[sender->type][LIST_TYPE_CAR](sender, LIST_TYPE_CAR);
	int player_index = ((DRIVER_ENTITY *)driver->data)->player_index;
	int car_finished;
	int loop;

	if (racing_data.boost && ((CAR_ENTITY *)sender->data)->number_of_laps < racing_data.number_of_laps)
	{
		if (player_index >= 0 && player_index < maximum_local_players)
		{
			racing_data.new_boosts[player_index] = 1;
			racing_data.new_boosts_time[player_index] = 0.0f;
			racing_data.boost_remaining[player_index] = NUMBER_OF_BOOSTS * BOOST_TIME;
			play_application_ingame_2d_sound_effect(13);
		}
		((CAR_ENTITY *)sender->data)->number_of_boosts = NUMBER_OF_BOOSTS;
	}
	gameplay_update_best_lap(sender);
	car_finished = ((CAR_ENTITY *)sender->data)->finished_flag;
	if (!car_finished)
	{
		car_finished = gameplay_lap(sender, racing_data.number_of_laps);
		((CAR_ENTITY *)sender->data)->finished_flag = car_finished;
		if (car_finished == 1)
		{
			if (player_index >= 0 && player_index < maximum_local_players)
				racing_data.player_finished[player_index] = 1;
			if (!racing_data.winner)
				racing_data.winner = sender;
			give_car_to_computer(sender);

			for (loop = 0; loop < racing_data.number_of_players; loop++)
			{
				car_finished = ((CAR_ENTITY *)racing_data.player_entity[loop]->data)->finished_flag;
				if (car_finished == -1 || car_finished == 0)
					return;
			}

			notify_entity(MESSAGE_TYPE_GAMEPLAY_END_RACE, get_gameplay_entity(), get_gameplay_entity());
		}
		else if (player_index == 0)
		{
			int game_type = get_gameflow_gameplay_type();

			if (game_type == GAME_TYPE_RACING || game_type == GAME_TYPE_RACELINE)
			{
				int laps_to_go = racing_data.number_of_laps - (((CAR_ENTITY *)sender->data)->number_of_laps - 1);

				play_application_ingame_2d_sound_effect(5);
				play_application_speech_laps_to_go(laps_to_go);
			}
		}
	}
}

// FUNCTION: 0x4f40d0
void racing_end_race(void)
{
	if (!get_attract_mode_running())
		racing_generate_results();
	deinitialise_racing_gameplay();
}

static int racing_get_player_index(ENTITY *car_en)
{
	ENTITY *driver = fn_get_entity_parent[car_en->type][LIST_TYPE_CAR](car_en, LIST_TYPE_CAR);

	if (!driver)
		return -1;
	return ((DRIVER_ENTITY *)driver->data)->player_index;
}

// FUNCTION: 0x4f40f0
void racing_start_boost(ENTITY *car_en)
{
	int player = racing_get_player_index(car_en);
	CAR_ENTITY *raw = (CAR_ENTITY *)car_en->data;

	if (player < 0 || player >= MAXIMUM_PLAYERS)
		return;
	if (get_gameflow_race_state() != 3)
	{
		raw->boost_time = 0.0f;
		return;
	}
	if (racing_data.boost_remaining[player] > 0.0f)
	{
		if (!racing_data.boost_holding[player])
		{
			racing_data.boost_holding[player] = 1;
			play_application_ingame_2d_sound_effect(4);
		}
		raw->boost_time = racing_data.boost_remaining[player];
		raw->update_function = racing_update_boost;
	}
	else
	{
		if (!racing_data.boost_holding[player])
		{
			racing_data.boost_holding[player] = 1;
			play_application_ingame_speech(1, 0);
			play_application_ingame_2d_sound_effect(3);
		}
		raw->boost_time = 0.0f;
	}
}

void racing_use_boost(ENTITY *car_en)
{
	int player = racing_get_player_index(car_en);
	CAR_ENTITY *raw = (CAR_ENTITY *)car_en->data;

	if (player < 0 || player >= MAXIMUM_PLAYERS)
		return;
	if (get_gameflow_race_state() != 3)
	{
		raw->boost_time = 0.0f;
		return;
	}
	if (racing_data.boost_remaining[player] > 0.0f)
	{
		if (!racing_data.boost_holding[player])
		{
			racing_data.boost_holding[player] = 1;
			play_application_ingame_2d_sound_effect(4);
		}
		racing_data.boost_remaining[player] = MAX(racing_data.boost_remaining[player] - rigid_body_delta_time, 0.0f);
		raw->number_of_boosts = racing_data.boost_remaining[player] > BOOST_TIME ? 1 : 0;
		raw->boost_time = racing_data.boost_remaining[player];
		raw->update_function = racing_update_boost;
	}
	else
		raw->boost_time = 0.0f;
}

void racing_stop_boost(ENTITY *car_en)
{
	int player = racing_get_player_index(car_en);

	if (player >= 0 && player < MAXIMUM_PLAYERS)
		racing_data.boost_holding[player] = 0;
	((CAR_ENTITY *)car_en->data)->boost_time = 0.0f;
}

// FUNCTION: 0x4f4190
void racing_update_boost(ENTITY *car_en)
{
	CAR_ENTITY *raw;
	float boost_time;
	CAR_MODEL *model;
	CAR_ENTITY *car;
	VECTOR *position;
	VECTOR *velocity;
	void *sound;

	raw = car_en->data;
	car = raw;
	boost_time = raw->boost_time;
	model = raw->car_model;
	if (boost_time > 0.0f && get_gameflow_race_state() == 3)
	{
		position = &raw->viewpoint.position;
		velocity = &raw->velocity;
		if (raw->control_type == 5)
		{
			sound = raw->boost_sound;
			if (!sound)
			{
				raw->boost_sound = start_any_sound(6);
				raw->boost_sound = update_any_sound(raw->boost_sound, position, velocity, 1.0f);
			}
			else
				raw->boost_sound = update_any_sound(sound, position, velocity, 1.0f);
		}
		model->nitro = BOOST_POWER;
	}
	else
	{
		if (raw->boost_sound)
			raw->boost_sound = stop_any_sound(raw->boost_sound);
		model->nitro = 0.0f;
		car->update_function = NULL;
	}
}

// FUNCTION: 0x4f4280
void racing_generate_results(void)
{
	int loop;

	gameplay_set_results(racing_data.winner, racing_data.number_of_players);

	for (loop = 0; loop < racing_data.number_of_players; loop++)
	{
		float best_lap_time = ((CAR_ENTITY *)racing_data.player_entity[loop]->data)->best_lap_time;
		int position = ((CAR_ENTITY *)racing_data.player_entity[loop]->data)->position;

		gameplay_set_player_results(loop, racing_data.player_finished[loop], position, best_lap_time);
	}

	if (!racing_data.boost)
		insert_session_lap_times_into_highscores(get_session_entity());
}

// FUNCTION: 0x4f4300
void racing_overlay(ENTITY *car_en, int player)
{
	float last_lap_time;
	float boost_time;
	ENTITY *driver;
	float lap_time;
	int number_of_boosts;
	float best_lap_time;
	int player_index;
	int position;
	int lap;

	position = ((CAR_ENTITY *)car_en->data)->position;
	hud_draw_position(0x30a, position, racing_data.number_of_cars, 0);
	lap = ((CAR_ENTITY *)car_en->data)->number_of_laps;
	lap = CLAMP(lap, 1, racing_data.number_of_laps);
	hud_draw_lap(0x306, lap, racing_data.number_of_laps);
	lap_time = ((CAR_ENTITY *)car_en->data)->lap_time;
	last_lap_time = ((CAR_ENTITY *)car_en->data)->last_lap_time;
	best_lap_time = ((CAR_ENTITY *)car_en->data)->best_lap_time;
	hud_draw_lap_times(lap_time, last_lap_time, best_lap_time);
	if (racing_data.boost)
	{
		driver = fn_get_entity_parent[car_en->type][LIST_TYPE_CAR](car_en, LIST_TYPE_CAR);
		player_index = ((DRIVER_ENTITY *)driver->data)->player_index;
		if (player >= 0 && player < maximum_local_players)
		{
			if (racing_data.new_boosts[player])
			{
				hud_draw_boosts(racing_data.new_boosts_time[player], 1.0f, NUMBER_OF_BOOSTS, 1);
				racing_data.new_boosts_time[player] += game_delta_time;
				racing_data.new_boosts_time[player] = CLAMP(racing_data.new_boosts_time[player], 0.0f, 1.0f);
				if (racing_data.new_boosts_time[player] == 1.0f)
				{
					racing_data.new_boosts[player] = 0;
					racing_data.new_boosts_time[player] = 0.0f;
					play_application_ingame_speech(2, 0);
				}
			}
			else
			{
				float rem = racing_data.boost_remaining[player];

				if (rem >= NUMBER_OF_BOOSTS * BOOST_TIME)
				{
					number_of_boosts = NUMBER_OF_BOOSTS;
					boost_time = BOOST_TIME;
				}
				else if (rem > BOOST_TIME)
				{
					number_of_boosts = 1;
					boost_time = rem - BOOST_TIME;
				}
				else
				{
					number_of_boosts = 0;
					boost_time = rem;
				}
				hud_draw_boosts(boost_time, BOOST_TIME, number_of_boosts, 0);
			}
		}
	}
	if (racing_data.number_of_players > 1 && racing_data.player_finished[player])
		hud_draw_player_finished(player, position);
}
